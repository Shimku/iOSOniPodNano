// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * ScummVM's "null" backend replaced by one for the iPod nano 7G under Linux
 * (copied over backends/platform/null/null.cpp at build time; ScummVM is
 * GPL-3.0-or-later, and so is this file).
 *
 * Screen: the game's 320 x 200 picture scaled 1.2 times to 384 x 240 in the
 * middle of the sideways 432 x 240 screen; ScummVM's own menus (the "global
 * main menu": save, load, quit) at the screen's 432 x 240.
 * Touch is the mouse:
 *   tap: the pointer goes there and clicks (walk, use, choose)
 *   press and hold (half a second): right click
 *   slide: moves the pointer without clicking (in ScummVM's menus: drags)
 * Buttons: Power: ScummVM's menu (save, load, quit; Power again closes it)
 *   Play/Pause: Escape (skip a cut-scene)   Volume +: skip a line
 *   Volume -: the game's own menu
 * Sound: ScummVM mixes at 22050 Hz; a thread plays it at 44100 Hz through
 * sound/nanosnd.h (nano7_sound.c), so the wired volume ceiling (kernel) and
 * Bluetooth headphones (btpcm) work as for every program.
 * Files: the games are read from the iPod (mounted read-only); ScummVM is
 * started with its settings file and saved games in /tmp/scummvm (RAM), and
 * this backend adds no other places to write.
 */
#define FORBIDDEN_SYMBOL_ALLOW_ALL
#include "common/scummsys.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "common/events.h"
#include "common/config-manager.h"
#include "common/fs.h"
#include "backends/modular-backend.h"
#include "backends/saves/default/default-saves.h"
#include "backends/timer/default/default-timer.h"
#include "backends/events/default/default-events.h"
#include "backends/graphics/graphics.h"
#include "backends/mixer/mixer.h"
#include "backends/fs/posix/posix-fs-factory.h"
#include "backends/audiocd/default/default-audiocd.h"
#include "audio/mixer_intern.h"
#include "graphics/surface.h"
#include "base/main.h"

extern "C" {
int n7snd_open(void);		/* nano7_sound.c: 0 = good, < 0 = -errno */
int n7snd_write(const int16_t *buf, unsigned frames);	/* 44100 Hz stereo */
void n7snd_close(void);
int n7snd_bt(void);
}

/* runtime support that libsupc++ expects (see tools/musl-cxxrt.c) is linked
 * by tools/musl-c++ */

#define VW 432
#define VH 240

static volatile sig_atomic_t g_stop;
static void on_stop(int s)
{
	(void)s;
	g_stop = 1;
}

static double now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static double cpu_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---------------- mutex ---------------- */
class N7Mutex : public Common::MutexInternal {
public:
	N7Mutex() {
		pthread_mutexattr_t a;

		pthread_mutexattr_init(&a);
		pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
		pthread_mutex_init(&_m, &a);
	}
	~N7Mutex() override { pthread_mutex_destroy(&_m); }
	bool lock() override { return !pthread_mutex_lock(&_m); }
	bool unlock() override { return !pthread_mutex_unlock(&_m); }
private:
	pthread_mutex_t _m;
};

/* ---------------- graphics ---------------- */
class N7Graphics : public GraphicsManager {
public:
	N7Graphics(uint32 *fb, int stride) : _fb(fb), _stride(stride) {
		memset(_pal, 0, sizeof(_pal));
		memset(_cpal, 0, sizeof(_cpal));
		memset(_pal32, 0, sizeof(_pal32));
		memset(_cpal32, 0, sizeof(_cpal32));
		_ov = new uint16[VW * VH];
		memset(_ov, 0, VW * VH * 2);
		initSize(320, 200, nullptr);
	}
	~N7Graphics() override {
		delete[] _game;
		delete[] _ov;
		delete[] _cur;
	}

	bool hasFeature(OSystem::Feature f) const override {
		return f == OSystem::kFeatureCursorPalette;
	}
	void setFeatureState(OSystem::Feature f, bool enable) override {
		if (f == OSystem::kFeatureCursorPalette) {
			_cpalOn = enable;
			_dirty = true;
		}
	}
	bool getFeatureState(OSystem::Feature f) const override {
		return f == OSystem::kFeatureCursorPalette && _cpalOn;
	}

#ifdef USE_RGB_COLOR
	Graphics::PixelFormat getScreenFormat() const override {
		return Graphics::PixelFormat::createFormatCLUT8();
	}
	Common::List<Graphics::PixelFormat> getSupportedFormats() const override {
		Common::List<Graphics::PixelFormat> l;

		l.push_back(Graphics::PixelFormat::createFormatCLUT8());
		return l;
	}
#endif

	void initSize(uint w, uint h, const Graphics::PixelFormat *format) override {
		(void)format;
		if (w < 1 || h < 1 || w > 640 || h > 480)
			w = 320, h = 200;
		if (!_game || w != _w || h != _h) {
			delete[] _game;
			_w = w;
			_h = h;
			_game = new byte[w * h];
		}
		memset(_game, 0, _w * _h);
		_screen.init(_w, _h, _w, _game, Graphics::PixelFormat::createFormatCLUT8());
		/* fit the screen, keeping the shape: 320 x 200 -> 384 x 240 */
		if (_w * VH > _h * VW) {
			_sw = VW;
			_sh = _h * VW / _w;
		} else {
			_sh = VH;
			_sw = _w * VH / _h;
		}
		_ox = (VW - _sw) / 2;
		_oy = (VH - _sh) / 2;
		_changeId++;
		_dirty = true;
	}
	int getScreenChangeID() const override { return _changeId; }
	void beginGFXTransaction() override {}
	OSystem::TransactionError endGFXTransaction() override { return OSystem::kTransactionSuccess; }
	int16 getHeight() const override { return _h; }
	int16 getWidth() const override { return _w; }

	void setPalette(const byte *c, uint start, uint num) override {
		for (uint i = 0; i < num && start + i < 256; i++) {
			memcpy(_pal + 3 * (start + i), c + 3 * i, 3);
			_pal32[start + i] = (uint32)c[3 * i] << 16 | c[3 * i + 1] << 8 | c[3 * i + 2];
		}
		_dirty = true;
	}
	void grabPalette(byte *c, uint start, uint num) const override {
		memcpy(c, _pal + 3 * start, 3 * num);
	}
	void setCursorPalette(const byte *c, uint start, uint num) override {
		for (uint i = 0; i < num && start + i < 256; i++) {
			memcpy(_cpal + 3 * (start + i), c + 3 * i, 3);
			_cpal32[start + i] = (uint32)c[3 * i] << 16 | c[3 * i + 1] << 8 | c[3 * i + 2];
		}
		_cpalOn = true;
		_dirty = true;
	}

	void copyRectToScreen(const void *buf, int pitch, int x, int y, int w, int h) override {
		const byte *s = (const byte *)buf;

		if (x < 0) { s -= x; w += x; x = 0; }
		if (y < 0) { s -= y * pitch; h += y; y = 0; }
		if (x + w > (int)_w) w = _w - x;
		if (y + h > (int)_h) h = _h - y;
		for (int j = 0; j < h; j++)
			memcpy(_game + (y + j) * _w + x, s + j * pitch, w > 0 ? w : 0);
		_dirty = true;
	}
	Graphics::Surface *lockScreen() override { return &_screen; }
	void unlockScreen() override { _dirty = true; }
	void fillScreen(uint32 col) override {
		memset(_game, (int)col, _w * _h);
		_dirty = true;
	}
	void fillScreen(const Common::Rect &r, uint32 col) override {
		Common::Rect c = r;

		c.clip(Common::Rect(_w, _h));
		for (int j = c.top; j < c.bottom; j++)
			memset(_game + j * _w + c.left, (int)col, c.width());
		_dirty = true;
	}
	void setShakePos(int dx, int dy) override {
		_shx = dx;
		_shy = dy;
		_dirty = true;
	}
	void setFocusRectangle(const Common::Rect &r) override { (void)r; }
	void clearFocusRectangle() override {}

	void showOverlay(bool inGUI) override {
		(void)inGUI;
		if (!_ovOn) {
			_ovOn = true;
			_dirty = true;
		}
	}
	void hideOverlay() override {
		if (_ovOn) {
			_ovOn = false;
			_dirty = true;
		}
	}
	bool isOverlayVisible() const override { return _ovOn; }
	Graphics::PixelFormat getOverlayFormat() const override {
		return Graphics::PixelFormat(2, 5, 6, 5, 0, 11, 5, 0, 0);
	}
	void clearOverlay() override {
		/* the game picture, darkened, under the menu */
		for (int y = 0; y < VH; y++)
			for (int x = 0; x < VW; x++) {
				uint32 c = gamePixel(x, y);
				uint r = (c >> 16 & 0xff) / 3, g = (c >> 8 & 0xff) / 3, b = (c & 0xff) / 3;

				_ov[y * VW + x] = (uint16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
			}
		_dirty = true;
	}
	void grabOverlay(Graphics::Surface &s) const override {
		for (int y = 0; y < VH && y < s.h; y++)
			memcpy((byte *)s.getPixels() + y * s.pitch, _ov + y * VW, 2 * MIN<int>(VW, s.w));
	}
	void copyRectToOverlay(const void *buf, int pitch, int x, int y, int w, int h) override {
		const byte *s = (const byte *)buf;

		if (x < 0) { s -= x * 2; w += x; x = 0; }
		if (y < 0) { s -= y * pitch; h += y; y = 0; }
		if (x + w > VW) w = VW - x;
		if (y + h > VH) h = VH - y;
		for (int j = 0; j < h; j++)
			memcpy(_ov + (y + j) * VW + x, s + j * pitch, w > 0 ? 2 * w : 0);
		_dirty = true;
	}
	int16 getOverlayHeight() const override { return VH; }
	int16 getOverlayWidth() const override { return VW; }

	bool showMouse(bool visible) override {
		bool old = _curOn;

		_curOn = visible;
		_dirty = true;
		return old;
	}
	void warpMouse(int x, int y) override {
		_mx = x;
		_my = y;
		_dirty = true;
	}
	void setMouseCursor(const void *buf, uint w, uint h, int hx, int hy, uint32 key,
			    const Graphics::PixelFormat *format, const byte *mask, frac_t sx, frac_t sy) override {
		(void)format; (void)mask; (void)sx; (void)sy;
		delete[] _cur;
		_cur = nullptr;
		_cw = _ch = 0;
		if (!buf || !w || !h || w > 256 || h > 256)
			return;
		_cur = new byte[w * h];
		memcpy(_cur, buf, w * h);
		_cw = w;
		_ch = h;
		_chx = hx;
		_chy = hy;
		_ckey = (byte)key;
		_dirty = true;
	}

	/* the pointer, in the coordinates of what is shown (game or menu) */
	void setMouse(int x, int y) { _mx = x; _my = y; _dirty = true; }
	int mouseX() const { return _mx; }
	int mouseY() const { return _my; }

	/* screen position (sideways view) -> game or menu coordinates */
	void viewToCur(int vx, int vy, int &x, int &y) const {
		if (_ovOn) {
			x = vx;
			y = vy;
		} else {
			x = (vx - _ox) * (int)_w / _sw;
			y = (vy - _oy) * (int)_h / _sh;
		}
		x = CLIP<int>(x, 0, (_ovOn ? VW : (int)_w) - 1);
		y = CLIP<int>(y, 0, (_ovOn ? VH : (int)_h) - 1);
	}

	void updateScreen() override {
		if (!_dirty)
			return;
		_dirty = false;
		_frames++;
		draw();
	}

	unsigned frames() const { return _frames; }

private:
	uint32 gamePixel(int vx, int vy) const {
		int gx, gy;

		if (vx < _ox || vx >= _ox + _sw || vy < _oy || vy >= _oy + _sh)
			return 0;
		gx = (vx - _ox) * (int)_w / _sw - _shx;
		gy = (vy - _oy) * (int)_h / _sh - _shy;
		if (gx < 0 || gx >= (int)_w || gy < 0 || gy >= (int)_h)
			return 0;
		return _pal32[_game[gy * _w + gx]];
	}

	void draw() {
		static int16 xm[VW], ym[VH];
		const uint32 *cp = _cpalOn ? _cpal32 : _pal32;
		/* the pointer's box in screen coordinates */
		int cx0 = 0, cx1 = -1, cy0 = 0, cy1 = -1;

		if (!_ovOn)
			for (int i = 0; i < VW; i++) {
				int g = i - _ox;

				xm[i] = (int16)(g < 0 || g >= _sw ? -1 : g * (int)_w / _sw - _shx);
				if (xm[i] >= (int)_w)
					xm[i] = -1;
			}
		if (!_ovOn)
			for (int j = 0; j < VH; j++) {
				int g = j - _oy;

				ym[j] = (int16)(g < 0 || g >= _sh ? -1 : g * (int)_h / _sh - _shy);
				if (ym[j] >= (int)_h)
					ym[j] = -1;
			}
		if (_curOn && _cur) {
			if (_ovOn) {
				cx0 = _mx - _chx;
				cy0 = _my - _chy;
				cx1 = cx0 + _cw;
				cy1 = cy0 + _ch;
			} else {
				cx0 = _ox + (_mx - _chx) * _sw / (int)_w;
				cy0 = _oy + (_my - _chy) * _sh / (int)_h;
				cx1 = _ox + (_mx - _chx + _cw) * _sw / (int)_w + 1;
				cy1 = _oy + (_my - _chy + _ch) * _sh / (int)_h + 1;
			}
		}
		for (int x = 0; x < VW; x++) {
			uint32 *col = _fb + x * _stride + (VH - 1);	/* column x, y = 0 */
			int incur = x >= cx0 && x < cx1;

			if (_ovOn) {
				const uint16 *o = _ov + x;

				for (int y = 0; y < VH; y++, o += VW) {
					uint c = *o;

					col[-y] = 0xff000000u | (c >> 11) << 19 | (c >> 13) << 16 | ((c >> 5) & 63) << 10 |
						  ((c >> 9) & 3) << 8 | (c & 31) << 3 | (c >> 2 & 7);
				}
			} else {
				int gx = xm[x];

				if (gx < 0) {
					for (int y = 0; y < VH; y++)
						col[-y] = 0xff000000u;
				} else {
					const byte *g = _game + gx;

					for (int y = 0; y < VH; y++)
						col[-y] = ym[y] < 0 ? 0xff000000u : _pal32[g[ym[y] * _w]] | 0xff000000u;
				}
			}
			if (incur)
				for (int y = MAX(cy0, 0); y < cy1 && y < VH; y++) {
					int px, py;

					if (_ovOn) {
						px = x - cx0;
						py = y - cy0;
					} else {
						px = (x - _ox) * (int)_w / _sw - (_mx - _chx);
						py = (y - _oy) * (int)_h / _sh - (_my - _chy);
					}
					if (px < 0 || py < 0 || px >= (int)_cw || py >= (int)_ch)
						continue;
					byte c = _cur[py * _cw + px];
					if (c != _ckey)
						col[-y] = cp[c] | 0xff000000u;
				}
		}
	}

	uint32 *_fb;
	int _stride;
	byte *_game = nullptr;
	uint _w = 0, _h = 0;
	int _sw = VW, _sh = VH, _ox = 0, _oy = 0, _shx = 0, _shy = 0;
	Graphics::Surface _screen;
	byte _pal[768], _cpal[768];
	uint32 _pal32[256], _cpal32[256];
	bool _cpalOn = false, _ovOn = false, _curOn = false, _dirty = true;
	uint16 *_ov;
	byte *_cur = nullptr;
	uint _cw = 0, _ch = 0;
	int _chx = 0, _chy = 0, _mx = 0, _my = 0;
	byte _ckey = 0;
	int _changeId = 0;
	unsigned _frames = 0;
};

/* ---------------- sound ---------------- */
#define MIX_RATE 22050
#define MIX_FRAMES 512

class N7Mixer : public MixerManager {
public:
	void init() override {
		_mixer = new Audio::MixerImpl(MIX_RATE, true, MIX_FRAMES);
		if (n7snd_open() < 0) {
			printf("scummvm: no sound\n");
			_mixer->setReady(false);
			return;
		}
		_mixer->setReady(true);
		_run = true;
		if (pthread_create(&_t, nullptr, thread, this)) {
			_run = false;
			n7snd_close();
			return;
		}
		printf("scummvm: sound on (%s, 22050 Hz played at 44100 Hz)\n", n7snd_bt() ? "Bluetooth" : "wired");
	}
	void suspendAudio() override { _audioSuspended = true; }
	int resumeAudio() override {
		if (!_audioSuspended)
			return -2;
		_audioSuspended = false;
		return 0;
	}
	void stop() {
		if (_run) {
			_run = false;
			pthread_join(_t, nullptr);
			n7snd_close();
		}
	}
	~N7Mixer() override { stop(); }
private:
	static void *thread(void *p) {
		N7Mixer *m = (N7Mixer *)p;
		static int16 in[MIX_FRAMES * 2], out[MIX_FRAMES * 4];

		while (m->_run) {
			if (m->_audioSuspended)
				memset(in, 0, sizeof(in));
			else
				m->_mixer->mixCallback((byte *)in, sizeof(in));
			for (int i = 0; i < MIX_FRAMES; i++) {
				int j = i + 1 < MIX_FRAMES ? i + 1 : i;

				out[4 * i] = in[2 * i];
				out[4 * i + 1] = in[2 * i + 1];
				out[4 * i + 2] = (int16)((in[2 * i] + in[2 * j]) / 2);
				out[4 * i + 3] = (int16)((in[2 * i + 1] + in[2 * j + 1]) / 2);
			}
			if (n7snd_write(out, MIX_FRAMES * 2) < 0)
				usleep(20000);
		}
		return nullptr;
	}
	volatile bool _run = false;
	pthread_t _t;
};

/* CD music: the freeware games here are the floppy versions (Drascula's
 * music is a separate download that needs MP3/Ogg/FLAC, left out); say the
 * tracks are there, so no "rip your CD" message comes up, and play none */
class N7AudioCD : public DefaultAudioCDManager {
public:
	bool existExtractedCDAudioFiles(uint track) override {
		(void)track;
		return true;
	}
};

/* ---------------- the system ---------------- */
struct QEv {
	Common::Event ev;
	double at;
};

/* per game: Volume - (the game's own menu) and Volume + (skip a line) */
struct GameKeys {
	const char *id;
	Common::KeyCode menu, skip;
	uint16 menuAscii, skipAscii;
};
static const GameKeys game_keys[] = {
	{ "sky", Common::KEYCODE_F5, Common::KEYCODE_PERIOD, Common::ASCII_F5, '.' },
	{ "queen", Common::KEYCODE_F1, Common::KEYCODE_SPACE, Common::ASCII_F1, ' ' },
	{ "lure", Common::KEYCODE_F5, Common::KEYCODE_INVALID, Common::ASCII_F5, 0 },
	{ "drascula", Common::KEYCODE_F10, Common::KEYCODE_SPACE, Common::ASCII_F10, ' ' },
};

class OSystem_Nano7 : public ModularMixerBackend, public ModularGraphicsBackend, Common::EventSource {
public:
	OSystem_Nano7(uint32 *fb, int stride, int ts, int bt, const char *game) :
		_fb(fb), _stride(stride), _ts(ts), _bt(bt) {
		_fsFactory = new POSIXFilesystemFactory();
		_keys = nullptr;
		for (const GameKeys &k : game_keys)
			if (game && !strcmp(game, k.id))
				_keys = &k;
	}

	void initBackend() override {
		_start = now_s();
		_cpu0 = cpu_s();
		_timerManager = new DefaultTimerManager();
		_eventManager = new DefaultEventManager(this);
		_savefileManager = new DefaultSaveFileManager();
		_graphicsManager = _gfx = new N7Graphics(_fb, _stride);
		_mixerManager = _mix = new N7Mixer();
		_mixerManager->init();
		_audiocdManager = new N7AudioCD();
		BaseBackend::initBackend();
	}

	bool pollEvent(Common::Event &event) override {
		((DefaultTimerManager *)getTimerManager())->checkTimers();
		if (g_stop) {
			g_stop = 0;
			event.type = Common::EVENT_QUIT;
			return true;
		}
		readInput();
		if (_qn && _q[0].at <= now_s()) {
			event = _q[0].ev;
			for (int i = 1; i < _qn; i++)
				_q[i - 1] = _q[i];
			_qn--;
			if (event.type == Common::EVENT_MOUSEMOVE || event.type == Common::EVENT_LBUTTONDOWN ||
			    event.type == Common::EVENT_LBUTTONUP || event.type == Common::EVENT_RBUTTONDOWN ||
			    event.type == Common::EVENT_RBUTTONUP) {
				/* the place is worked out now: the menu may have opened */
				int x, y;

				_gfx->viewToCur(_vx, _vy, x, y);
				event.mouse = Common::Point(x, y);
				_gfx->setMouse(x, y);
			} else {
				event.mouse = Common::Point(_gfx->mouseX(), _gfx->mouseY());
			}
			return true;
		}
		return false;
	}

	Common::MutexInternal *createMutex() override { return new N7Mutex(); }
	uint32 getMillis(bool skipRecord) override {
		(void)skipRecord;
		return (uint32)((now_s() - _start) * 1000);
	}
	void delayMillis(uint ms) override { usleep(ms * 1000); }
	void getTimeAndDate(TimeDate &td, bool skipRecord) const override {
		time_t t0 = time(nullptr);
		struct tm t;

		(void)skipRecord;
		localtime_r(&t0, &t);
		td.tm_sec = t.tm_sec;
		td.tm_min = t.tm_min;
		td.tm_hour = t.tm_hour;
		td.tm_mday = t.tm_mday;
		td.tm_mon = t.tm_mon;
		td.tm_year = t.tm_year;
		td.tm_wday = t.tm_wday;
	}
	void quit() override {
		report();
		exit(0);
	}
	void logMessage(LogMessageType::Type type, const char *message) override {
		FILE *o = type == LogMessageType::kError || type == LogMessageType::kWarning ? stderr : stdout;

		fputs(message, o);
		fflush(o);
	}
	void addSysArchivesToSearchSet(Common::SearchSet &s, int priority) override {
		(void)s;
		(void)priority;
	}

	void report() {
		double t = now_s() - _start, c = cpu_s() - _cpu0;

		if (_reported++ || !_gfx)
			return;	/* once, and only after a game (not for --help) */
		if (_mix)
			_mix->stop();
		printf("scummvm: %u pictures in %.1f s, processor time %.2f s (%.0f%%)\n",
		       _gfx ? _gfx->frames() : 0, t, c, t > 0 ? 100 * c / t : 0);
		{
			FILE *st = fopen("/proc/self/status", "r");
			char k[64];
			unsigned long v, hwm = 0, code = 0;

			while (st && fscanf(st, "%63s", k) == 1) {
				if (!strcmp(k, "VmHWM:") && fscanf(st, "%lu", &v) == 1)
					hwm = v;
				if (!strcmp(k, "RssShmem:") && fscanf(st, "%lu", &v) == 1)
					code = v;	/* the program, in /tmp */
			}
			if (st)
				fclose(st);
			printf("scummvm: peak memory %lu KB, of which the program's code %lu KB, the game %lu KB\n",
			       hwm, code, hwm - code);
		}
		printf("scummvm: used: taps %u, long presses %u, slides %u, buttons %u\n", _taps, _longs,
		       _slides, _buttons);
	}

private:
	void push(Common::EventType type, double delay, Common::KeyState k = Common::KeyState()) {
		if (_qn >= 64)
			return;
		double at = MAX(now_s() + delay, _qn ? _q[_qn - 1].at : 0.0);

		_q[_qn].ev = Common::Event();
		_q[_qn].ev.type = type;
		_q[_qn].ev.kbd = k;
		_q[_qn].at = at;
		_qn++;
	}

	void key(Common::KeyCode kc, uint16 ascii, int down) {
		if (kc == Common::KEYCODE_INVALID)
			return;
		push(down ? Common::EVENT_KEYDOWN : Common::EVENT_KEYUP, 0, Common::KeyState(kc, ascii));
	}

	/* touch: tap = click, hold = right click, slide = move */
	enum { T_NONE, T_WAIT, T_SLIDE, T_LONG };
	void touchFrame() {
		int vx = _ty, vy = 239 - _tx;	/* panel -> sideways view */
		double t = now_s();

		if (_tdown && _tmode == T_NONE) {
			_tmode = T_WAIT;
			_t0 = t;
			_sx = vx;
			_sy = vy;
			_settled = false;
			return;
		}
		if (_tdown && _tmode == T_WAIT) {
			if (!_settled && t - _t0 < 0.06)
				return;	/* the first position can be off */
			if (!_settled) {
				_settled = true;
				_sx = vx;
				_sy = vy;
			}
			if (abs(vx - _sx) > 12 || abs(vy - _sy) > 12) {
				_tmode = T_SLIDE;
				_slides++;
				_vx = _sx;
				_vy = _sy;
				push(Common::EVENT_MOUSEMOVE, 0);
				if (_gfx->isOverlayVisible()) {
					_dragBtn = true;
					push(Common::EVENT_LBUTTONDOWN, 0);
				}
			} else if (t - _t0 >= 0.5) {
				_tmode = T_LONG;
				_longs++;
				_vx = _sx;
				_vy = _sy;
				push(Common::EVENT_MOUSEMOVE, 0);
				push(Common::EVENT_RBUTTONDOWN, 0.03);
			}
		}
		if (_tdown && _tmode == T_SLIDE && (vx != _vx || vy != _vy)) {
			_vx = vx;
			_vy = vy;
			push(Common::EVENT_MOUSEMOVE, 0);
		}
		if (!_tdown) {
			if (_tmode == T_WAIT) {
				_taps++;
				_vx = _settled ? _sx : vx;
				_vy = _settled ? _sy : vy;
				push(Common::EVENT_MOUSEMOVE, 0);
				push(Common::EVENT_LBUTTONDOWN, 0.03);
				push(Common::EVENT_LBUTTONUP, 0.1);
			} else if (_tmode == T_LONG) {
				push(Common::EVENT_RBUTTONUP, 0.1);
			} else if (_tmode == T_SLIDE && _dragBtn) {
				push(Common::EVENT_LBUTTONUP, 0.03);
			}
			_dragBtn = false;
			_tmode = T_NONE;
		}
	}

	void readInput() {
		struct input_event e;

		while (_ts >= 0 && read(_ts, &e, sizeof(e)) == sizeof(e)) {
			if (e.type == EV_ABS && e.code == ABS_X) _tx = e.value;
			if (e.type == EV_ABS && e.code == ABS_Y) _ty = e.value;
			if (e.type == EV_KEY && e.code == BTN_TOUCH)
				_tdown = e.value;
			if (e.type == EV_SYN)
				touchFrame();
		}
		if (_tdown && _tmode == T_WAIT)
			touchFrame();	/* the hold timer */
		while (_bt >= 0 && read(_bt, &e, sizeof(e)) == sizeof(e)) {
			int d;

			if (e.type != EV_KEY || e.value == 2)
				continue;
			d = e.value;
			_buttons += d;
			switch (e.code) {
			case KEY_POWER:
				if (_gfx->isOverlayVisible() || !d) {
					key(Common::KEYCODE_ESCAPE, Common::ASCII_ESCAPE, d);
				} else {
					push(Common::EVENT_MAINMENU, 0);
				}
				break;
			case KEY_PLAYPAUSE:
				key(Common::KEYCODE_ESCAPE, Common::ASCII_ESCAPE, d);
				break;
			case KEY_VOLUMEUP:
				if (_keys)
					key(_keys->skip, _keys->skipAscii, d);
				break;
			case KEY_VOLUMEDOWN:
				if (_keys)
					key(_keys->menu, _keys->menuAscii, d);
				break;
			}
		}
	}

	uint32 *_fb;
	int _stride, _ts, _bt;
	const GameKeys *_keys;
	N7Graphics *_gfx = nullptr;
	N7Mixer *_mix = nullptr;
	double _start = 0, _cpu0 = 0;
	QEv _q[64];
	int _qn = 0;
	int _tx = 0, _ty = 0, _tdown = 0, _tmode = T_NONE, _sx = 0, _sy = 0, _vx = 0, _vy = 0;
	bool _settled = false, _dragBtn = false;
	double _t0 = 0;
	unsigned _taps = 0, _longs = 0, _slides = 0, _buttons = 0;
	int _reported = 0;
};

OSystem *OSystem_NULL_create(bool silenceLogs)
{
	(void)silenceLogs;
	return nullptr;
}

static int open_by_name(const char *want)
{
	char path[32], name[64];

	for (int i = 0; i < 8; i++) {
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK);
		if (fd < 0)
			continue;
		name[0] = 0;
		ioctl(fd, EVIOCGNAME(sizeof(name)), name);
		if (strstr(name, want))
			return fd;
		close(fd);
	}
	return -1;
}

/* started by "scummvm" (scummvm_start.c), which has done the checks and
 * owns the screen hand-over; the last argument is the game's id */
int main(int argc, char *argv[])
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	int fbfd = open("/dev/fb0", O_RDWR), res;
	void *fb;
	OSystem_Nano7 *sys;

	if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
	    v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
		fprintf(stderr, "scummvm: no 240 x 432 screen\n");
		return 2;
	}
	fb = mmap(nullptr, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (fb == MAP_FAILED) {
		perror("scummvm: mmap");
		return 2;
	}
	setvbuf(stdout, nullptr, _IOLBF, 0);
	signal(SIGTERM, on_stop);
	signal(SIGINT, on_stop);
	signal(SIGHUP, on_stop);
	sys = new OSystem_Nano7((uint32 *)fb, (int)(f.line_length / 4), open_by_name("touch"),
				open_by_name("buttons"), argc > 1 ? argv[argc - 1] : nullptr);
	g_system = sys;
	res = scummvm_main(argc, argv);
	sys->report();
	g_system->destroy();
	return res;
}
