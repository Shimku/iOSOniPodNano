// SPDX-License-Identifier: GPL-2.0-or-later
/* decode.c: see decode.h */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "minimp3.h"
#include "minimp4.h"	/* its code is in mp4.c (it clashes with minimp3) */
#include <neaacdec.h>

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "decode.h"

#define BUF_FRAMES 4608	/* holds one decoded frame of any kind (AAC HE: 2048) */

struct pending {		/* decoded frames not handed out yet */
	int16_t pcm[BUF_FRAMES * 2];
	unsigned int n, pos;
};

/* ---- WAV ---- */
struct wav {
	struct pending p;
	unsigned int bits, bpf;
	uint32_t left;
};

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

static int wav_open(struct dec *d, char *err, size_t el)
{
	uint8_t h[12], ck[8], fmt[40];
	unsigned int ch = 0, bits = 0, rate = 0, ok = 0;
	struct wav *w;
	uint32_t len;

	if (fread(h, 1, 12, d->f) != 12)
		return -1;
	for (;;) {
		if (fread(ck, 1, 8, d->f) != 8) {
			snprintf(err, el, "no sound data in this WAV");
			return -1;
		}
		len = le32(ck + 4);
		if (!memcmp(ck, "fmt ", 4)) {
			memset(fmt, 0, sizeof(fmt));
			if (fread(fmt, 1, len < sizeof(fmt) ? len : sizeof(fmt), d->f) < 16)
				return -1;
			if (len > sizeof(fmt))
				fseek(d->f, len - sizeof(fmt), SEEK_CUR);
			if (len & 1)
				fseek(d->f, 1, SEEK_CUR);
			ch = le16(fmt + 2);
			rate = le32(fmt + 4);
			bits = le16(fmt + 14);
			ok = (le16(fmt) == 1 || le16(fmt) == 0xfffe) && ch >= 1 && ch <= 8 &&
			     (bits == 8 || bits == 16 || bits == 24 || bits == 32) &&
			     rate >= 4000 && rate <= 192000;
			continue;
		}
		if (!memcmp(ck, "data", 4))
			break;
		fseek(d->f, len + (len & 1), SEEK_CUR);
	}
	if (!ok) {
		snprintf(err, el, "this WAV is not plain PCM (%u channels, %u bits)", ch, bits);
		return -1;
	}
	w = calloc(1, sizeof(*w));
	if (!w)
		return -1;
	w->bits = bits;
	w->bpf = ch * bits / 8;
	w->left = len;
	d->priv = w;
	d->rate = rate;
	d->channels = ch;
	d->total = len / w->bpf;
	snprintf(d->what, sizeof(d->what), "WAV, %u Hz, %u-bit, %s", rate, bits,
		 ch == 1 ? "mono" : ch == 2 ? "stereo" : "multichannel");
	return 0;
}

static int wav_read(struct dec *d, int16_t *out, unsigned int max)
{
	struct wav *w = d->priv;
	uint8_t buf[4096];
	unsigned int n, i, o = w->bits / 8;
	size_t want;

	if (w->left < w->bpf)
		return 0;
	want = sizeof(buf) / w->bpf;
	if (want > max)
		want = max;
	if (want > w->left / w->bpf)
		want = w->left / w->bpf;
	n = fread(buf, w->bpf, want, d->f);
	w->left -= n * w->bpf;
	for (i = 0; i < n; i++)
		for (unsigned int c = 0; c < 2; c++) {
			const uint8_t *s = buf + i * w->bpf + (c < d->channels ? c : 0) * o;

			out[2 * i + c] = w->bits == 8 ? (int16_t)((s[0] - 128) << 8) : (int16_t)le16(s + o - 2);
		}
	return n;
}

/* ---- MP3 ---- */
struct mp3 {
	struct pending p;
	mp3dec_t dec;
	uint8_t buf[16384];
	size_t have;
	int eof;
};

static int mp3_frame(struct dec *d, struct mp3 *m, mp3dec_frame_info_t *fi)
{
	for (;;) {
		int samples;
		size_t used;

		if (!m->eof && m->have < sizeof(m->buf)) {
			size_t n = fread(m->buf + m->have, 1, sizeof(m->buf) - m->have, d->f);

			if (!n)
				m->eof = 1;
			m->have += n;
		}
		if (!m->have)
			return 0;
		samples = mp3dec_decode_frame(&m->dec, m->buf, m->have, m->p.pcm, fi);
		used = fi->frame_bytes;
		if (!used) {
			if (m->eof)
				return 0;
			used = m->have > 1 ? m->have - 1 : m->have;
		}
		memmove(m->buf, m->buf + used, m->have - used);
		m->have -= used;
		if (samples) {
			if (fi->channels == 1)	/* mono -> stereo, in place from the end */
				for (int i = samples - 1; i >= 0; i--)
					m->p.pcm[2 * i] = m->p.pcm[2 * i + 1] = m->p.pcm[i];
			m->p.n = samples;
			m->p.pos = 0;
			return samples;
		}
	}
}

static int mp3_open(struct dec *d, char *err, size_t el)
{
	struct mp3 *m = calloc(1, sizeof(*m));
	mp3dec_frame_info_t fi;
	struct stat st;

	if (!m)
		return -1;
	d->priv = m;
	m->have = fread(m->buf, 1, sizeof(m->buf), d->f);
	if (m->have >= 10 && !memcmp(m->buf, "ID3", 3)) {	/* skip an ID3v2 tag */
		uint32_t tag = 10 + ((m->buf[6] & 0x7f) << 21 | (m->buf[7] & 0x7f) << 14 |
				     (m->buf[8] & 0x7f) << 7 | (m->buf[9] & 0x7f));

		if (m->buf[5] & 0x10)
			tag += 10;
		fseek(d->f, tag, SEEK_SET);
		m->have = fread(m->buf, 1, sizeof(m->buf), d->f);
	}
	mp3dec_init(&m->dec);
	if (!mp3_frame(d, m, &fi)) {
		snprintf(err, el, "no MP3 frames found");
		return -1;
	}
	d->rate = fi.hz;
	d->channels = fi.channels;
	if (fi.bitrate_kbps && !fstat(fileno(d->f), &st))	/* estimate */
		d->total = (unsigned long)((double)st.st_size * 8 / (fi.bitrate_kbps * 1000.0) * fi.hz);
	snprintf(d->what, sizeof(d->what), "MP3, %d Hz, %d kbit/s, %s", fi.hz, fi.bitrate_kbps,
		 fi.channels == 1 ? "mono" : "stereo");
	return 0;
}

/* ---- AAC in MP4 / M4A ---- */
struct m4a {
	struct pending p;
	MP4D_demux_t mp4;
	NeAACDecHandle aac;
	unsigned int track, next;
	uint8_t *frame;
	unsigned int frame_cap;
};

static int m4a_read_cb(int64_t off, void *buf, size_t size, void *token)
{
	FILE *f = token;

	if (fseeko(f, off, SEEK_SET))
		return 1;
	return fread(buf, 1, size, f) != size;
}

static int m4a_open(struct dec *d, char *err, size_t el)
{
	struct m4a *m = calloc(1, sizeof(*m));
	NeAACDecConfigurationPtr cfg;
	unsigned long rate;
	unsigned char ch;
	struct stat st;
	unsigned int i;

	if (!m || fstat(fileno(d->f), &st))
		return -1;
	d->priv = m;
	if (!MP4D_open(&m->mp4, m4a_read_cb, d->f, st.st_size)) {
		snprintf(err, el, "not a readable MP4/M4A file");
		return -1;
	}
	for (i = 0; i < m->mp4.track_count; i++)
		if (m->mp4.track[i].handler_type == MP4D_HANDLER_TYPE_SOUN)
			break;
	if (i == m->mp4.track_count) {
		snprintf(err, el, "no sound in this MP4 file");
		return -1;
	}
	m->track = i;
	if (m->mp4.track[i].object_type_indication != MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3 ||
	    !m->mp4.track[i].dsi_bytes) {
		snprintf(err, el, "this M4A is not AAC (ALAC and others are not supported)");
		return -1;
	}
	m->aac = NeAACDecOpen();
	cfg = NeAACDecGetCurrentConfiguration(m->aac);
	cfg->outputFormat = FAAD_FMT_16BIT;
	cfg->downMatrix = 1;
	NeAACDecSetConfiguration(m->aac, cfg);
	if ((signed char)NeAACDecInit2(m->aac, (unsigned char *)m->mp4.track[i].dsi, m->mp4.track[i].dsi_bytes,
			  &rate, &ch) < 0) {
		snprintf(err, el, "AAC set-up not understood");
		return -1;
	}
	d->rate = rate;
	d->channels = ch;
	if (m->mp4.track[i].timescale)
		d->total = (unsigned long)((double)(((uint64_t)m->mp4.track[i].duration_hi << 32) |
						    m->mp4.track[i].duration_lo) * rate /
					   m->mp4.track[i].timescale);
	snprintf(d->what, sizeof(d->what), "AAC (M4A), %lu Hz, %u kbit/s, %s", rate,
		 m->mp4.track[i].avg_bitrate_bps / 1000, ch == 1 ? "mono" : "stereo");
	return 0;
}

static int m4a_frame(struct dec *d, struct m4a *m)
{
	MP4D_track_t *t = &m->mp4.track[m->track];

	while (m->next < t->sample_count) {
		unsigned int bytes, dts, pts, dur;
		int sync;
		MP4D_file_offset_t off = MP4D_frame_offset(&m->mp4, m->track, m->next++, &bytes,
							   &dts, &pts, &dur, &sync);
		NeAACDecFrameInfo fi;
		int16_t *s;

		if (!bytes || bytes > 1 << 20)
			continue;
		if (bytes > m->frame_cap) {
			free(m->frame);
			m->frame_cap = bytes * 2;
			m->frame = malloc(m->frame_cap);
			if (!m->frame)
				return -1;
		}
		if (fseeko(d->f, off, SEEK_SET) || fread(m->frame, 1, bytes, d->f) != bytes)
			return -1;
		s = NeAACDecDecode(m->aac, &fi, m->frame, bytes);
		if (fi.error || !s || !fi.samples || !fi.channels)
			continue;	/* skip a bad frame */
		{
			unsigned int frames = fi.samples / fi.channels, i;

			if (frames > BUF_FRAMES)
				frames = BUF_FRAMES;
			for (i = 0; i < frames; i++) {
				m->p.pcm[2 * i] = s[i * fi.channels];
				m->p.pcm[2 * i + 1] = s[i * fi.channels + (fi.channels > 1)];
			}
			m->p.n = frames;
			m->p.pos = 0;
			if (fi.samplerate && fi.samplerate != d->rate)
				d->rate = fi.samplerate;	/* HE-AAC: SBR doubles it */
			return frames;
		}
	}
	return 0;
}

/* ---- common ---- */
int dec_open(struct dec *d, const char *path, char *err, size_t el)
{
	uint8_t m[12] = { 0 };

	memset(d, 0, sizeof(*d));
	snprintf(err, el, "cannot read it");
	d->f = fopen(path, "rb");
	if (!d->f) {
		snprintf(err, el, "cannot open it");
		return -1;
	}
	if (fread(m, 1, 12, d->f) < 4)
		goto fail;
	fseek(d->f, 0, SEEK_SET);
	if (!memcmp(m, "RIFF", 4) && !memcmp(m + 8, "WAVE", 4))
		d->kind = DEC_WAV;
	else if (!memcmp(m + 4, "ftyp", 4))
		d->kind = DEC_M4A;
	else
		d->kind = DEC_MP3;
	if ((d->kind == DEC_WAV ? wav_open : d->kind == DEC_M4A ? m4a_open : mp3_open)(d, err, el) == 0)
		return 0;
fail:
	dec_close(d);
	return -1;
}

int dec_read(struct dec *d, int16_t *buf, unsigned int max)
{
	struct pending *p = d->priv;
	unsigned int n;

	if (d->kind == DEC_WAV)
		return wav_read(d, buf, max);
	if (p->pos == p->n) {
		mp3dec_frame_info_t fi;
		int r = d->kind == DEC_MP3 ? mp3_frame(d, d->priv, &fi) : m4a_frame(d, d->priv);

		if (r <= 0)
			return r;
	}
	n = p->n - p->pos;
	if (n > max)
		n = max;
	memcpy(buf, p->pcm + 2 * p->pos, n * 4);
	p->pos += n;
	return n;
}

void dec_close(struct dec *d)
{
	if (d->kind == DEC_M4A && d->priv) {
		struct m4a *m = d->priv;

		if (m->aac)
			NeAACDecClose(m->aac);
		MP4D_close(&m->mp4);
		free(m->frame);
	}
	free(d->priv);
	d->priv = NULL;
	if (d->f)
		fclose(d->f);
	d->f = NULL;
}
