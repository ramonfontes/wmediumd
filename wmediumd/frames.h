/*
 *	wmediumd, wireless medium simulator for mac80211_hwsim kernel module
 *	Frame records: what the medium did with each frame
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
 */

#ifndef WMEDIUMD_FRAMES_H_
#define WMEDIUMD_FRAMES_H_

#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>

/*
 * With -f PATH, wmediumd sends one datagram to the Unix socket PATH for
 * each frame it queues, once it has decided the frame's attempts: when the
 * frame starts on the medium, at which rates it was tried and how often,
 * whether it was acknowledged, and its first bytes. A reader can account
 * every frame's airtime by its type from them.
 *
 * Records are sent without waiting. A reader that falls behind loses
 * records, and the next record of the same band says how many, up to
 * 2^32 - 1. Without a reader (none bound, gone, or shut for reading) a
 * record is lost uncounted, and every band's count goes back to 0: a
 * reader that comes later is told only of what it missed itself. The
 * medium never waits. The reader's queue holds net.unix.max_dgram_qlen
 * records at most.
 *
 * All fields are little-endian:
 *
 *   offset  size  field
 *        0     4  magic "SKFR"
 *        4     2  version, 2
 *        6     2  header length: 48 + 8 n
 *        8     8  start of the frame on the medium, CLOCK_MONOTONIC [ns]
 *       16     4  the time the medium is busy with it, as wmediumd
 *                 charges it: each attempt's DIFS and TXTIME, backoff,
 *                 failed attempts' ACK timeouts [us]
 *       20     4  records of this frame's band (2.4 GHz or other) lost
 *                 since the last one sent, while there was a reader
 *       24     4  frequency [MHz]
 *       28     4  HWSIM_TX_CTL_* and HWSIM_TX_STAT_* flags
 *       32     4  signal at the receiver [dBm], signed; unicast only
 *       36     6  transmitter: the station's address, the frame's
 *                 second address
 *       42     2  frame length [bytes]
 *       44     1  n, attempts that follow: rates tried, 0 to 4
 *       45     1  0
 *       46     2  bytes of the frame after the attempts: at most 512
 *       48   8 n  attempts, in the order tried, each:
 *                   0  1  rate index (HWSIM_ATTR_TX_INFO), signed
 *                   1  1  tries at that rate, 1 or more
 *                   2  2  MAC80211_HWSIM_TX_RC_* flags
 *                   4  4  TXTIME of one try [us]
 *   48 + 8 n       the frame's first bytes
 */

#define FRAMES_MAGIC		"SKFR"
#define FRAMES_VERSION		2
#define FRAMES_HEADER		48
#define FRAMES_ATTEMPT		8
#define FRAMES_MAX_ATTEMPTS	4
#define FRAMES_MAX_PREFIX	512
/* The send buffer, which holds the records in flight: 1 to 2 KiB each
 * with its socket buffer, so 8000 or more */
#define FRAMES_SNDBUF		(16 * 1024 * 1024)

struct frame_attempt {
	int idx;		/* rate index */
	unsigned int tries;	/* tries at that rate */
	uint16_t flags;		/* MAC80211_HWSIM_TX_RC_* */
	int txtime;		/* [us] */
};

struct frames {
	int sock;		/* -1: no records */
	struct sockaddr_un addr;
	socklen_t addrlen;
	uint32_t lost[2];	/* per band: 2.4 GHz, other */
};

/* No records until frames_open(). */
void frames_init(struct frames *frames);

/* Records go to the Unix datagram socket at path. Returns 0, or -1 with
 * errno set. */
int frames_open(struct frames *frames, const char *path);

/* The record of a frame that starts on the medium at start (CLOCK_MONOTONIC)
 * and keeps it busy for charge [us]. */
void frames_report(struct frames *frames, const struct timespec *start,
		   int charge, uint32_t freq, int flags, int signal,
		   const uint8_t *transmitter, const uint8_t *data,
		   size_t data_len, const struct frame_attempt *attempts,
		   int n_attempts);

#endif /* WMEDIUMD_FRAMES_H_ */
