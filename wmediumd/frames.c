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

#include <endian.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "frames.h"

void frames_init(struct frames *frames)
{
	memset(frames, 0, sizeof(*frames));
	frames->sock = -1;
}

int frames_open(struct frames *frames, const char *path)
{
	size_t len = strlen(path);
	int sndbuf = FRAMES_SNDBUF;

	if (len >= sizeof(frames->addr.sun_path)) {
		errno = ENAMETOOLONG;
		return -1;
	}

	frames->sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
			      0);
	if (frames->sock < 0)
		return -1;

	/* A record in flight counts against the sender's buffer until it is
	 * read: the default holds a few hundred. Past wmem_max with
	 * CAP_NET_ADMIN, which wmediumd has for hwsim anyway. */
	if (setsockopt(frames->sock, SOL_SOCKET, SO_SNDBUFFORCE, &sndbuf,
		       sizeof(sndbuf)) < 0)
		setsockopt(frames->sock, SOL_SOCKET, SO_SNDBUF, &sndbuf,
			   sizeof(sndbuf));

	frames->addr.sun_family = AF_UNIX;
	memcpy(frames->addr.sun_path, path, len + 1);
	frames->addrlen = offsetof(struct sockaddr_un, sun_path) + len + 1;
	return 0;
}

static uint8_t *put16(uint8_t *p, uint16_t v)
{
	v = htole16(v);
	memcpy(p, &v, sizeof(v));
	return p + sizeof(v);
}

static uint8_t *put32(uint8_t *p, uint32_t v)
{
	v = htole32(v);
	memcpy(p, &v, sizeof(v));
	return p + sizeof(v);
}

static uint8_t *put64(uint8_t *p, uint64_t v)
{
	v = htole64(v);
	memcpy(p, &v, sizeof(v));
	return p + sizeof(v);
}

void frames_report(struct frames *frames, const struct timespec *start,
		   int charge, uint32_t freq, int flags, int signal,
		   const uint8_t *transmitter, const uint8_t *data,
		   size_t data_len, const struct frame_attempt *attempts,
		   int n_attempts)
{
	uint8_t record[FRAMES_HEADER + FRAMES_ATTEMPT * FRAMES_MAX_ATTEMPTS +
		       FRAMES_MAX_PREFIX];
	int band = freq < 3000 ? 0 : 1;
	size_t prefix;
	uint8_t *p = record;
	int i;

	if (frames->sock < 0)
		return;

	if (n_attempts > FRAMES_MAX_ATTEMPTS)
		n_attempts = FRAMES_MAX_ATTEMPTS;
	prefix = data_len < FRAMES_MAX_PREFIX ? data_len : FRAMES_MAX_PREFIX;

	memcpy(p, FRAMES_MAGIC, 4);
	p += 4;
	p = put16(p, FRAMES_VERSION);
	p = put16(p, FRAMES_HEADER + FRAMES_ATTEMPT * n_attempts);
	p = put64(p, (uint64_t)start->tv_sec * 1000000000ULL +
		     (uint64_t)start->tv_nsec);
	p = put32(p, charge);
	p = put32(p, frames->lost[band]);
	p = put32(p, freq);
	p = put32(p, flags);
	p = put32(p, (uint32_t)signal);
	memcpy(p, transmitter, 6);
	p += 6;
	p = put16(p, data_len);
	*p++ = n_attempts;
	*p++ = 0;
	p = put16(p, prefix);
	for (i = 0; i < n_attempts; i++) {
		*p++ = (uint8_t)(int8_t)attempts[i].idx;
		*p++ = attempts[i].tries;
		p = put16(p, attempts[i].flags);
		p = put32(p, attempts[i].txtime);
	}
	memcpy(p, data, prefix);
	p += prefix;

	if (sendto(frames->sock, record, p - record, MSG_DONTWAIT | MSG_NOSIGNAL,
		   (struct sockaddr *)&frames->addr, frames->addrlen) >= 0) {
		frames->lost[band] = 0;
		return;
	}
	/* The reader's queue or the send buffer is full: lost, and the next
	 * record of the band says so. */
	if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) {
		if (frames->lost[band] < UINT32_MAX)
			frames->lost[band]++;
		return;
	}
	/* Anything else is no reader (none bound, gone, or shut for reading):
	 * nobody to tell, and a reader that comes later is told only of what
	 * it missed itself, on every band. */
	memset(frames->lost, 0, sizeof(frames->lost));
}
