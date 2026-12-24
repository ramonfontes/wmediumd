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

#ifndef WMEDIUMD_RATES_H_
#define WMEDIUMD_RATES_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * The rate of one transmission attempt, as mac80211_hwsim reports it:
 * the rate index (HWSIM_ATTR_TX_INFO) and the rate flags
 * (HWSIM_ATTR_TX_INFO_FLAGS). Section numbers refer to IEEE 802.11-2020.
 */

/* MAC80211_HWSIM_TX_RC_* (mac80211_hwsim.h) */
#define HWSIM_TX_RC_USE_SHORT_PREAMBLE	(1 << 2)
#define HWSIM_TX_RC_MCS			(1 << 3)
#define HWSIM_TX_RC_40_MHZ_WIDTH	(1 << 5)
#define HWSIM_TX_RC_SHORT_GI		(1 << 7)
#define HWSIM_TX_RC_VHT_MCS		(1 << 8)
#define HWSIM_TX_RC_80_MHZ_WIDTH	(1 << 9)
#define HWSIM_TX_RC_160_MHZ_WIDTH	(1 << 10)

/* The coding rates of 802.11's convolutional code (17.3.5.6, 19.3.11.6). */
enum fec_rate {
	FEC_RATE_1_2,
	FEC_RATE_2_3,
	FEC_RATE_3_4,
	FEC_RATE_5_6,
};

enum phy {
	PHY_DSSS,	/* 1, 2, 5.5, 11 Mb/s (2.4 GHz) */
	PHY_OFDM,	/* 6 to 54 Mb/s */
	PHY_HT,
	PHY_VHT,
};

struct tx_rate {
	enum phy phy;
	/* DSSS, OFDM: index among the PHY's rates; HT, VHT: MCS of a stream */
	int mcs;
	int nss;		/* spatial streams */
	int width;		/* channel width [MHz] */
	bool sgi;		/* short guard interval */
	bool short_preamble;	/* DSSS */
	int mqam;		/* constellation size */
	enum fec_rate fec;
	/* OFDM, HT, VHT: data bits per symbol; DSSS: rate [100 kb/s] */
	int dbps;
};

/*
 * Decode a rate index and its MAC80211_HWSIM_TX_RC_* flags for a frame on
 * freq [MHz]. Returns false for a rate 802.11 does not define (e.g. VHT
 * MCS 9 on one stream at 20 MHz) or the band does not have.
 */
bool tx_rate_decode(int idx, unsigned int flags, uint32_t freq,
		    struct tx_rate *rate);

/* 6 Mb/s, the band's lowest OFDM rate */
void tx_rate_ofdm_6(uint32_t freq, struct tx_rate *rate);

/* Duration [us] of a PPDU carrying a frame of len bytes (TXTIME). */
int tx_rate_duration(const struct tx_rate *rate, int len, uint32_t freq);

/*
 * Probability that a frame of len bytes is lost at snr [dB], the SNR of
 * the link over a 20 MHz noise bandwidth. A wider channel spreads the
 * same power over more noise and every stream gets a share of it: the
 * frame sees snr - 10 log10(width / 20) - 10 log10(nss). No MIMO gain is
 * modelled.
 */
double tx_rate_error_prob(const struct tx_rate *rate, double snr, int len);

/*
 * The legacy rate index of the band (HWSIM_ATTR_RX_RATE) to report a
 * frame received at this rate with: the kernel takes only legacy rates.
 * An HT or VHT frame maps to the OFDM rate with the same modulation and
 * coding (64-QAM 5/6 and 256-QAM to 54 Mb/s).
 */
int tx_rate_rx_index(const struct tx_rate *rate, uint32_t freq);

/* per.c: frame error probability of a modulation and coding at snr [dB] */
double modulation_error_prob(double snr, int mqam, enum fec_rate fec,
			     int frame_len);

#endif /* WMEDIUMD_RATES_H_ */
