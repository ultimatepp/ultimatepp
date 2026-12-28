#ifndef __nDraw_plugin_png__
#define __nDraw_plugin_png__

#include <Draw/Draw.h>

#if defined(PLATFORM_WIN32) && defined(flagWIC)
// WIC backend: PNG support served by plugin/wic. PNGRaster is an alias of
// the universal WICRaster (which accepts every whitelisted container), and
// PNGEncoder shims the plugin/png option interface onto WICPNGEncoder.
#include <plugin/wic/wic.h>
#endif

namespace Upp {

#if defined(PLATFORM_WIN32) && defined(flagWIC)

using PNGRaster = WICRaster;

class PNGEncoder : public WICPNGEncoder {
public:
	// Interlace and IMAGE_MASK have no WIC knob: WIC never writes
	// interlaced PNGs, tRNS is codec-owned (documented deviations -
	// see wic.h).
	PNGEncoder(int bpp = 32, ImageKind kind = IMAGE_UNKNOWN, bool interlace = false)
		: WICPNGEncoder(bpp) {}
	PNGEncoder& Interlace(bool b = true)         { return *this; }  // no-op
	PNGEncoder& Bpp(int b)                        { WICPNGEncoder::Bpp(b); return *this; }
};

#else

INITIALIZE(PNGRaster);

class PNGRaster : public StreamRaster {
	class Data;
	One<Data> data;

public:
	PNGRaster();
	~PNGRaster();

	virtual bool    Create();
	virtual Size    GetSize();
	virtual Info    GetInfo();
	virtual Line    GetLine(int line);
	virtual const RGBA *GetPalette();
	virtual int     GetPaletteCount();
	virtual const RasterFormat *GetFormat();

private:
	bool            Init();
};

class PNGEncoder : public StreamRasterEncoder {
	class Data;
	One<Data> data;

public:
	PNGEncoder(int bpp = 32, ImageKind kind = IMAGE_UNKNOWN, bool interlace = false);
	~PNGEncoder();

	virtual int  GetPaletteCount();
	virtual void Start(Size sz);
	virtual void WriteLineRaw(const byte *data);

	PNGEncoder&  Bpp(int b)                      { bpp = b; return *this; }
	PNGEncoder&  Interlace(int b = true)         { interlace = b; return *this; }

private:
	int          bpp;
	ImageKind    kind;
	bool         interlace;
};

#endif // WIC

}

#endif
