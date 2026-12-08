#ifndef _plugin_wic_wic_h_
#define _plugin_wic_wic_h_

#include <Draw/Draw.h>

namespace Upp {

#ifdef PLATFORM_WIN32

// Windows Imaging Component (WIC) based raster support.
//
// Purpose: allow Windows builds to load and store images through the
// operating system imaging stack instead of libpng / libjpeg-turbo /
// libtiff, removing those vcpkg dependencies. Covers PNG, JPEG, TIFF,
// BMP and GIF. Non-Windows builds are unaffected: this package compiles
// to nothing there.
//
// One decode class serves every container WIC understands. Create()
// verifies the container and refuses the ones we do not manage (ICO and
// other exotic containers), so their traditional plugins keep precedence.

class WICRaster : public StreamRaster {
public:
	class Data;
	One<Data> data;

public:
	bool    Create() override;
	Size    GetSize() override;
	Info    GetInfo() override;
	Line    GetLine(int line) override;
	int     GetPaletteCount() override;
	const RGBA *GetPalette() override;
	const RasterFormat *GetFormat() override;
	int     GetPageCount() override;
	int     GetActivePage() const override;
	void    SeekPage(int page) override;
	int     GetPageDelay(int n) override;
	Rect    GetPageRect(int n) override;
	int     GetPageDisposal(int n) override;

	Value   GetMetaData(String id) override;
	void    EnumMetaData(Vector<String>& id_list) override;

	WICRaster();
	virtual ~WICRaster();                    // destructors stay 'virtual'
};

using WICPNGRaster = WICRaster;
using WICJPGRaster = WICRaster;
using WICTIFRaster = WICRaster;
using WICBMPRaster = WICRaster;
using WICGIFRaster = WICRaster;

// Generic WIC stream encoder, configured with the container format GUID.
// Scanlines arrive from RasterEncoder as standard U++ RGBA (b, g, r, a byte
// order on Windows), which is byte-identical to WIC 32bppBGRA. WIC performs
// any format conversion the container needs (e.g. JPEG drops alpha,
// GIF quantizes).
class WICStreamEncoder : public StreamRasterEncoder {
public:
	class Data;
	One<Data> data;

	GUID   container;
	double quality;   // 0..100, used for JPEG
	int    bpp;       // advisory, TIFF bits-per-pixel

	WICStreamEncoder(const GUID& container_);
	virtual ~WICStreamEncoder();

	WICStreamEncoder& Quality(int q) { quality = q; return *this; }

	int  GetPaletteCount() override;
	void Start(Size sz) override;
	void WriteLineRaw(const byte *data) override;
};

// Concrete encoders are declared here and defined in wicupp.cpp so that
// the WIC GUIDs stay local to this package (no windowscodecs.lib / uuid.lib
// needed by includers).

class WICPNGEncoder : public WICStreamEncoder {
public:
	WICPNGEncoder();
};

class WICJPGEncoder : public WICStreamEncoder {
public:
	WICJPGEncoder(int q = 50);
};

class WICTIFEncoder : public WICStreamEncoder {
public:
	WICTIFEncoder(int bpp = 24);
};

class WICBMPEncoder : public WICStreamEncoder {
public:
	WICBMPEncoder();
};

class WICGIFEncoder : public WICStreamEncoder {
public:
	WICGIFEncoder();
};

bool IsWICJPG(StreamRaster *s);

// Diagnostic: human-readable trace of the last encoder run(s):
// "<container>:<stage>=0x<hresult>;..." Accumulated across attempts.
// Empty when everything succeeded.
String WICDiag();

// Compilation timestamp of wicupp.cpp - lets tests verify they run
// against a freshly built plugin.
const char *WICBuildStamp();

#else
// Windows-only package. Nothing to expose on other platforms; the header
// must still be includable so that dependent packages can be built
// unconditionally.
#endif

}

#endif
