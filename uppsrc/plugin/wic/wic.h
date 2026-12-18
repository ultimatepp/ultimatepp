#ifndef _plugin_wic_wic_h_
#define _plugin_wic_wic_h_

#include <Draw/Draw.h>

namespace Upp {

#if defined(PLATFORM_WIN32) && defined(flagWIC)

// Registration: wicupp.cpp defines INITIALIZER(WICRaster) (StreamRaster
// factory + SetIsJPGFn(IsWICJPG)). The INITIALIZE side lives HERE and is
// gated on flagWIC deliberately: automatic registration must only happen
// when flagWIC makes WIC THE backend (alias configuration, like every
// other plugin header). Without flagWIC the traditional plugins register
// their own factories and keep default service; WICRaster then serves
// only when explicitly instantiated, so both backends coexist and the
// choice stays with the application.
INITIALIZE(WICRaster);

#endif // flagWIC registration gate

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
	int     GetPageAspect(int n) override;
	int     GetPageDelay(int n) override;
	Image   GetExifThumbnail();   // plugin/jpg parity: EXIF thumbnail, empty if none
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
	int    bpp;       // TIFF/BMP bits-per-pixel (indexed 1..8 = packed rows)
	bool   gray;      // BMP Mono(): gray ramp palette, no framework palette
	String comment;   // GIF: written as a comment extension via the
	                  // metadata query writer in Commit (after frame init)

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
	// PNGEncoder bpp parity: 1/2/4/8 indexed, 24/32 direct. Interlace and
	// IMAGE_MASK have no WIC knob (documented deviation: WIC never writes
	// interlaced PNGs, tRNS is codec-owned).
	WICPNGEncoder(int bpp_);

	WICPNGEncoder& Bpp(int b)            { bpp = b; return *this; }
};

class WICJPGEncoder : public WICStreamEncoder {
public:
	WICJPGEncoder(int q = 50);
};

class WICTIFEncoder : public WICStreamEncoder {
public:
	WICTIFEncoder(int bpp = 24);

	// plugin/tif TIFEncoder::Bpp() parity.
	WICTIFEncoder& Bpp(int b)            { bpp = b; return *this; }
};

class WICBMPEncoder : public WICStreamEncoder {
public:
	WICBMPEncoder(int bpp_ = 24, bool mono_ = false);

	// plugin/bmp BMPEncoder setup-interface parity. Indexed bpp (1/4/8)
	// takes the packed-row path; 16 maps to 24 (WIC's BMP codec has no
	// 16-bpp encode format - documented deviation from BMPEncoder).
	WICBMPEncoder& Bpp(int b)            { bpp = b; return *this; }
	WICBMPEncoder& Mono(bool m = true)   { gray = m; return *this; }
};

class WICGIFEncoder : public WICStreamEncoder {
public:
	WICGIFEncoder();

	// plugin/gif GIFEncoder setup-interface parity. IgnoreAlpha is
	// accept-and-ignore by design: WIC's quantizer owns the transparent-
	// index choice and exposes no knob for it (documented deviation).
	// Comment is best-effort: the comment is handed to WIC's metadata
	// query writer ("/commentext/TextEntry"); this WIC build accepts the
	// write but does not serialize it into the GIF - if Microsoft fixes
	// the codec, comments start working with no change here.
	WICGIFEncoder& IgnoreAlpha(bool ia = true) { return *this; }
	WICGIFEncoder& Comment(const String& c) { comment = c; return *this; }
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
