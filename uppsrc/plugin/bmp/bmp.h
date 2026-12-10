#ifndef _plugin_bmp_bmp_h_
#define _plugin_bmp_bmp_h_

#include <Draw/Draw.h>

#if defined(PLATFORM_WIN32) && defined(flagWIC)
// WIC backend: BMP support served by plugin/wic. BMPRaster is an alias of
// the universal WICRaster, and BMPEncoder shims the plugin/bmp option
// interface onto WICBMPEncoder (Bpp is native; 16-bpp maps to 24 - WIC's
// BMP codec has no 16-bpp encode format, documented deviation; Mono keeps
// the gray-ramp behavior). ICO support (ReadIcon/WriteIcon) is a
// different container handled exclusively here, unaffected by the backend.
#include <plugin/wic/wic.h>
#endif

namespace Upp {

#if defined(PLATFORM_WIN32) && defined(flagWIC)

using BMPRaster = WICRaster;

class BMPEncoder : public WICBMPEncoder {
public:
	BMPEncoder(int _bpp = 24, bool gs = false)  : WICBMPEncoder(_bpp, gs) {}

	BMPEncoder& Bpp(int _bpp)                   { WICBMPEncoder::Bpp(_bpp); return *this; }
	BMPEncoder& Mono(bool gs = true)            { WICBMPEncoder::Mono(gs); return *this; }
};

#else

INITIALIZE(BMPRaster);

class BMPRaster : public StreamRaster {
	Size             size;
	int              row_bytes;
	Buffer<RGBA>     palette;
	Buffer<byte>     scanline;
	bool             topdown;
	int64            soff;
	RasterFormat     fmt;
	Raster::Info     info;
	One<ImageRaster> rle;
	bool             file;

public:
	virtual bool    Create();
	virtual Info    GetInfo();
	virtual Size    GetSize();
	virtual Line    GetLine(int line);
	virtual int     GetPaletteCount();
	virtual RGBA   *GetPalette();
	virtual const RasterFormat *GetFormat();

	BMPRaster(bool file = true) : file(file) {}
	~BMPRaster();
};

class BMPEncoder : public StreamRasterEncoder {
	int          row_bytes;
	int          linei;
	int64        soff;
	Buffer<byte> scanline;
	int          linebytes;

	int       bpp;
	bool      grayscale;

public:
	virtual int  GetPaletteCount();
	virtual void Start(Size sz);
	virtual void WriteLineRaw(const byte *data);

	BMPEncoder& Bpp(int _bpp)                  { bpp = _bpp; return *this; }
	BMPEncoder& Mono(bool gs = true)           { grayscale = gs; return *this; }

	BMPEncoder(int _bpp = 24, bool gs = false) { bpp = _bpp; grayscale = gs; }
};

#endif // WIC

enum {
	WI_MONO   = 0x01,
	WI_4BIT   = 0x02,
	WI_8BIT   = 0x04,
	WI_32BIT  = 0x08,
	WI_COLOR  = WI_4BIT | WI_8BIT | WI_32BIT, // recommended for XP
	WI_CURSOR = 0x10,
};

Vector<Image> ReadIcon(String data, bool just_best = false);
String        WriteIcon(const Vector<Image>& icons, int flags = WI_COLOR);

}

#endif
