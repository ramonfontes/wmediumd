/*
 *	wmediumd, wireless medium simulator for mac80211_hwsim kernel module
 *	Copyright (c) 2026 Alessandro Ferrara
 *
 *	This program is free software; you can redistribute it and/or
 *	modify it under the terms of the GNU General Public License
 *	as published by the Free Software Foundation; either version 2
 *	of the License, or (at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program; if not, write to the Free Software
 *	Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
 *	02110-1301, USA.
 */

/*
 * The 802.11 rates of mac80211_hwsim's transmission attempts: their
 * duration and error probability. Section numbers refer to IEEE
 * 802.11-2020.
 */

#include <math.h>

#include "rates.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof(a[0]))

/* PPDU fields [us] */
#define DSSS_LONG_PREAMBLE	192	/* preamble + PLCP header, 15.3.3 */
#define DSSS_SHORT_PREAMBLE	96	/* 16.2.2.3 */
#define LEG_PREAMBLE		16	/* L-STF + L-LTF, 17.3.3 */
#define L_SIG			4
#define HT_SIG			8	/* 19.3.9.4.3 */
#define HT_STF			4
#define VHT_SIG_A		8	/* 21.3.8.3.3 */
#define VHT_STF			4
#define VHT_SIG_B		4
#define LTF			4	/* each HT-LTF and VHT-LTF */
#define SYMBOL			4	/* OFDM symbol with the normal guard interval */
/* 2.4 GHz OFDM-based PPDUs end with a signal extension (18.3.2.4, 19.3.2) */
#define SIGNAL_EXTENSION	6

/* bits around the PSDU in the DATA field (17.3.5.2) */
#define SERVICE_BITS		16
#define TAIL_BITS		6
/*
 * BCC encoders: one for every rate up to 300 Mb/s, i.e. every HT rate of
 * up to two streams at 40 MHz and every VHT rate of up to two streams at
 * 40 MHz; more streams or a wider channel can use more, so their duration
 * here may come out one symbol short.
 */
#define N_ES			1
/* a VHT PSDU is an A-MPDU: an MPDU delimiter, padded to 4 octets (10.12) */
#define MPDU_DELIMITER		4

static const struct {
	int rate;	/* [100 kb/s] */
	int mqam;
	enum fec_rate fec;
} dsss[] = {
	/* DSSS and CCK are not OFDM: the error model uses the closest one */
	{ 10, 2, FEC_RATE_1_2 },
	{ 20, 2, FEC_RATE_1_2 },
	{ 55, 2, FEC_RATE_1_2 },
	{ 110, 4, FEC_RATE_1_2 },
};

/* 6, 9, 12, 18, 24, 36, 48 and 54 Mb/s (Table 17-4) */
static const struct {
	int dbps;
	int mqam;
	enum fec_rate fec;
} ofdm[] = {
	{ 24, 2, FEC_RATE_1_2 },
	{ 36, 2, FEC_RATE_3_4 },
	{ 48, 4, FEC_RATE_1_2 },
	{ 72, 4, FEC_RATE_3_4 },
	{ 96, 16, FEC_RATE_1_2 },
	{ 144, 16, FEC_RATE_3_4 },
	{ 192, 64, FEC_RATE_2_3 },
	{ 216, 64, FEC_RATE_3_4 },
};

/* HT MCS 0-7 of each stream (19.5) and VHT MCS 0-9 (21.5) */
static const struct {
	int mqam;
	enum fec_rate fec;
} mcs[] = {
	{ 2, FEC_RATE_1_2 },
	{ 4, FEC_RATE_1_2 },
	{ 4, FEC_RATE_3_4 },
	{ 16, FEC_RATE_1_2 },
	{ 16, FEC_RATE_3_4 },
	{ 64, FEC_RATE_2_3 },
	{ 64, FEC_RATE_3_4 },
	{ 64, FEC_RATE_5_6 },
	{ 256, FEC_RATE_3_4 },
	{ 256, FEC_RATE_5_6 },
};

static const int fec_num[] = { 1, 2, 3, 5 };
static const int fec_den[] = { 2, 3, 4, 6 };

/* HT-LTFs (Table 19-13) and VHT-LTFs (Table 21-13) per number of streams */
static const int ht_ltfs[] = { 1, 2, 4, 4 };
static const int vht_ltfs[] = { 1, 2, 4, 4, 6, 6, 8, 8 };

static bool band_2ghz(uint32_t freq)
{
	return freq < 3000;
}

/* data subcarriers of an HT or VHT PPDU (19.3.7, 21.3.7) */
static int data_subcarriers(int width)
{
	switch (width) {
	case 20:
		return 52;
	case 40:
		return 108;
	case 80:
		return 234;
	default:
		return 468;
	}
}

static int bits_per_symbol(int mqam)
{
	int bits = 0;

	while (mqam > 1) {
		mqam >>= 1;
		bits++;
	}
	return bits;
}

bool tx_rate_decode(int idx, unsigned int flags, uint32_t freq,
		    struct tx_rate *rate)
{
	int coded;

	if (idx < 0)
		return false;

	*rate = (struct tx_rate) { .nss = 1, .width = 20 };

	if (!(flags & (HWSIM_TX_RC_MCS | HWSIM_TX_RC_VHT_MCS))) {
		/* a legacy rate: its index among the band's rates */
		if (band_2ghz(freq) && idx < (int)ARRAY_SIZE(dsss)) {
			rate->phy = PHY_DSSS;
			rate->mcs = idx;
			rate->short_preamble =
				idx > 0 && (flags & HWSIM_TX_RC_USE_SHORT_PREAMBLE);
			rate->mqam = dsss[idx].mqam;
			rate->fec = dsss[idx].fec;
			rate->dbps = dsss[idx].rate;
			return true;
		}
		if (band_2ghz(freq))
			idx -= ARRAY_SIZE(dsss);
		if (idx >= (int)ARRAY_SIZE(ofdm))
			return false;
		rate->phy = PHY_OFDM;
		rate->mcs = idx;
		rate->mqam = ofdm[idx].mqam;
		rate->fec = ofdm[idx].fec;
		rate->dbps = ofdm[idx].dbps;
		return true;
	}

	if (flags & HWSIM_TX_RC_VHT_MCS) {
		rate->phy = PHY_VHT;
		rate->mcs = idx & 0xf;
		rate->nss = (idx >> 4) + 1;
		if (rate->mcs >= (int)ARRAY_SIZE(mcs) ||
		    rate->nss > (int)ARRAY_SIZE(vht_ltfs))
			return false;
	} else {
		/* HT MCS 0-31: eight per stream, the same modulation on each */
		rate->phy = PHY_HT;
		rate->mcs = idx % 8;
		rate->nss = idx / 8 + 1;
		if (rate->nss > (int)ARRAY_SIZE(ht_ltfs))
			return false;
	}

	if (flags & HWSIM_TX_RC_160_MHZ_WIDTH)
		rate->width = 160;
	else if (flags & HWSIM_TX_RC_80_MHZ_WIDTH)
		rate->width = 80;
	else if (flags & HWSIM_TX_RC_40_MHZ_WIDTH)
		rate->width = 40;
	rate->sgi = flags & HWSIM_TX_RC_SHORT_GI;
	rate->mqam = mcs[rate->mcs].mqam;
	rate->fec = mcs[rate->mcs].fec;

	/* N_DBPS = N_SD N_BPSCS R N_SS; 802.11 leaves out a fractional one */
	coded = data_subcarriers(rate->width) * bits_per_symbol(rate->mqam) *
		rate->nss * fec_num[rate->fec];
	if (coded % fec_den[rate->fec])
		return false;
	rate->dbps = coded / fec_den[rate->fec];
	return true;
}

void tx_rate_ofdm_6(uint32_t freq, struct tx_rate *rate)
{
	tx_rate_decode(band_2ghz(freq) ? ARRAY_SIZE(dsss) : 0, 0, freq, rate);
}

int tx_rate_duration(const struct tx_rate *rate, int len, uint32_t freq)
{
	int preamble, bits, symbols, data;

	switch (rate->phy) {
	case PHY_DSSS:
		/* 8 len bits at dbps x 100 kb/s, rounded up to the us */
		return (rate->short_preamble ? DSSS_SHORT_PREAMBLE :
					      DSSS_LONG_PREAMBLE) +
		       (80 * len + rate->dbps - 1) / rate->dbps;
	case PHY_OFDM:
		preamble = LEG_PREAMBLE + L_SIG;
		break;
	case PHY_HT:
		/* HT-mixed format (19.4.3) */
		preamble = LEG_PREAMBLE + L_SIG + HT_SIG + HT_STF +
			   LTF * ht_ltfs[rate->nss - 1];
		break;
	default:
		/* 21.4.3 */
		preamble = LEG_PREAMBLE + L_SIG + VHT_SIG_A + VHT_STF +
			   LTF * vht_ltfs[rate->nss - 1] + VHT_SIG_B;
		len = (len + MPDU_DELIMITER + 3) / 4 * 4;
		break;
	}

	bits = SERVICE_BITS + 8 * len + TAIL_BITS * N_ES;
	symbols = (bits + rate->dbps - 1) / rate->dbps;
	/* short GI: 3.6 us symbols, the data field rounded up to 4 us */
	data = rate->sgi ? SYMBOL * ((9 * symbols + 9) / 10) : SYMBOL * symbols;

	return preamble + data + (band_2ghz(freq) ? SIGNAL_EXTENSION : 0);
}

double tx_rate_error_prob(const struct tx_rate *rate, double snr, int len)
{
	snr -= 10 * log10(rate->width / 20.0) + 10 * log10(rate->nss);

	return modulation_error_prob(snr, rate->mqam, rate->fec, len);
}

int tx_rate_rx_index(const struct tx_rate *rate, uint32_t freq)
{
	int offset = band_2ghz(freq) ? ARRAY_SIZE(dsss) : 0;
	int i;

	switch (rate->phy) {
	case PHY_DSSS:
		return rate->mcs;
	case PHY_OFDM:
		return offset + rate->mcs;
	default:
		for (i = ARRAY_SIZE(ofdm) - 1; i >= 0; i--)
			if (ofdm[i].mqam == rate->mqam &&
			    ofdm[i].fec == rate->fec)
				return offset + i;
		/* no legacy rate with this coding: the next slower one */
		for (i = ARRAY_SIZE(ofdm) - 1; i >= 0; i--)
			if (ofdm[i].mqam <= rate->mqam &&
			    fec_num[ofdm[i].fec] * fec_den[rate->fec] <=
			    fec_num[rate->fec] * fec_den[ofdm[i].fec])
				return offset + i;
		return offset;
	}
}
