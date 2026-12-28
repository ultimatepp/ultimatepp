#include "wic.h"
#include "wicifd.h"

#ifdef PLATFORM_WIN32

// Windows headers, with the CY fence mirroring Core/App.cpp: on MSC, Core.h
// has renamed the SDK's CY type to win32_CY_ while including objidl.h and
// undef'ed the macro afterwards - so the rename must be re-armed around
// wincodec.h, whose ocidl.h references CY again. On mingw, Core.h included
// windows.h unfenced, objidl.h already declared the real CY typedef, and
// App.cpp's pattern is to #undef the macro before such headers - so mingw
// needs no fence at all.
// initguid.h keeps the WIC GUIDs local to this translation unit: no
// windowscodecs.lib / uuid.lib linkage needed.
#ifdef COMPILER_MSC
#define CY win32_CY_
#endif
#include <windows.h>
#include <ole2.h>
#include <objidl.h>
#include <initguid.h>
#include <wincodec.h>
#ifdef COMPILER_MSC
#undef CY
#endif

#include <stdlib.h>
#include <string.h>

// Some mingw winerror.h variants lack this STORAGE facility error code.
#ifndef STG_E_INVALIDSEEK
#define STG_E_INVALIDSEEK ((HRESULT)0x80030026L)
#endif

namespace Upp {

////////////////////////////////////////////////////////////////////////////////////////////////////
// Diagnostics - stage/HRESULT trace of the last encoder runs, exposed via
// WICDiag().

static String& sWICDiag()
{
	static String d;
	return d;
}

static String sWICStage(const char *stage, HRESULT hr)
{
	String s = stage;
	s << "=0x" << FormatIntHex((dword)((int)hr & 0xffffffff));
	return s;
}

String WICDiag()
{
	return sWICDiag();
}

// Success-path / informational traces are gated behind the WICDIAG_VERBOSE
// compile-time macro: in production builds WICDiag() only ever records
// failures (WICTRACE), so it stays empty when everything succeeded. Test
// builds may define WICDIAG_VERBOSE to also capture the flow traces
// (trydecode, pf=, bytes=, idx=, qm_hit/qm_miss, metamiss, ...).
#ifdef WICDIAG_VERBOSE
#define WICINFO(x) sWICDiag() << (x)
#else
#define WICINFO(x) do { } while(0)   // keep 'if(...) WICINFO(...)' sites warning-clean
#endif

// Build stamp: lets tests verify they are running against a freshly
// compiled plugin (Blitz/object caching otherwise hides stale binaries).
const char *WICBuildStamp()
{
	return __DATE__ " " __TIME__;
}

// Pending container attribution: the encoder Start() records the container
// name here; it is emitted only if a failure trace actually fires. This
// keeps failure traces attributable ("png: createencoder=0x...") without
// leaving a stray "png: " in the diag string on success.
static String sPendingContainer;

#define WICTRACE(stage, hr) \
	do { \
		sWICDiag() << sPendingContainer << sWICStage(stage, hr) << "; "; \
		sPendingContainer.Clear(); \
	} while(0)

static const char *sWICContainerName(const GUID& g)
{
	if(IsEqualGUID(g, GUID_ContainerFormatPng))  return "png";
	if(IsEqualGUID(g, GUID_ContainerFormatJpeg)) return "jpg";
	if(IsEqualGUID(g, GUID_ContainerFormatTiff)) return "tif";
	if(IsEqualGUID(g, GUID_ContainerFormatBmp))  return "bmp";
	if(IsEqualGUID(g, GUID_ContainerFormatGif)) return "gif";
	return "???";
}

static const char *sWICPFName(const GUID& g)
{
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppBGRA)) return "32bppBGRA";
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppBGR))  return "32bppBGR";
	if(IsEqualGUID(g, GUID_WICPixelFormat24bppBGR))  return "24bppBGR";
	if(IsEqualGUID(g, GUID_WICPixelFormat1bppIndexed)) return "1bppIndexed";
	if(IsEqualGUID(g, GUID_WICPixelFormat2bppIndexed)) return "2bppIndexed";
	if(IsEqualGUID(g, GUID_WICPixelFormat4bppIndexed)) return "4bppIndexed";
	if(IsEqualGUID(g, GUID_WICPixelFormat8bppIndexed)) return "8bppIndexed";
	return "other";
}

// Bit depth of a WIC pixel format, i.e. the SOURCE depth of a frame
// before any conversion to the 32bppBGRA decode target. Used by GetInfo
// for parity with the traditional plugins, which report the source
// depth (24 for a 24-bpp BMP/PNG, 8 for 8-bpp gray, ...). 0 = unknown.
static int sWICNativeBpp(const GUID& g)
{
	if(IsEqualGUID(g, GUID_WICPixelFormat1bppIndexed))    return 1;
	if(IsEqualGUID(g, GUID_WICPixelFormat2bppIndexed))    return 2;
	if(IsEqualGUID(g, GUID_WICPixelFormat4bppIndexed))    return 4;
	if(IsEqualGUID(g, GUID_WICPixelFormat8bppIndexed))    return 8;
	if(IsEqualGUID(g, GUID_WICPixelFormatBlackWhite))     return 1;
	if(IsEqualGUID(g, GUID_WICPixelFormat2bppGray))        return 2;
	if(IsEqualGUID(g, GUID_WICPixelFormat4bppGray))        return 4;
	if(IsEqualGUID(g, GUID_WICPixelFormat8bppGray))        return 8;
	if(IsEqualGUID(g, GUID_WICPixelFormat16bppGray))       return 16;
	if(IsEqualGUID(g, GUID_WICPixelFormat16bppBGR555))     return 16;
	if(IsEqualGUID(g, GUID_WICPixelFormat16bppBGR565))     return 16;
	if(IsEqualGUID(g, GUID_WICPixelFormat24bppBGR))        return 24;
	if(IsEqualGUID(g, GUID_WICPixelFormat24bppRGB))        return 24;
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppBGR))       return 32;
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppBGRA))      return 32;
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppRGB))       return 32;
	if(IsEqualGUID(g, GUID_WICPixelFormat32bppRGBA))      return 32;
	if(IsEqualGUID(g, GUID_WICPixelFormat48bppRGB))       return 48;
	if(IsEqualGUID(g, GUID_WICPixelFormat64bppRGBA))      return 64;
	return 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WICGuard - process-lifetime COM / WIC factory bootstrap

class WICGuard {
	bool cominit;

public:
	IWICImagingFactory *factory;

	void Init()
	{
		if(factory)
			return;
		HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
		cominit = SUCCEEDED(hr);
		if(FAILED(hr) && hr != RPC_E_CHANGED_MODE && hr != S_FALSE)
			return;
		// mingw headers DEFINE_GUID the IIDs (localized by initguid.h), while
		// the MSVC SDK defines IID_* externs in uuid.lib - use __uuidof there.
		CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
#ifdef _MSC_VER
		                 __uuidof(IWICImagingFactory),
#else
		                 IID_IWICImagingFactory,
#endif
		                 (void **)&factory);
	}

	IWICImagingFactory *operator->()        { return factory; }

	WICGuard()                              { cominit = false; factory = NULL; }
	~WICGuard()
	{
		if(factory)
			factory->Release();
		if(cominit)
			CoUninitialize();
	}
};

static WICGuard& WIC()
{
	static WICGuard w;
	ONCELOCK {
		w.Init();
	}
	return w;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WICMemStream - minimal writable in-memory IStream for encoder output.
//
// Some WIC encoders (notably BMP) do not write sequentially: they emit the
// pixel data first and seek back to patch the header, leaving the stream
// position somewhere inside the file. The produced length therefore cannot
// be taken from the position; this stream tracks the high-water mark of all
// bytes written (honoring SetSize), which is the true file length for every
// encoder behavior.

class WICMemStream : public IStream {
	byte  *ptr;
	int64  cap;
	int64  size;
	int64  pos;
	LONG   refs;

	bool Grow(int64 need)
	{
		if(need <= cap)
			return true;
		int64 nc = cap ? cap * 2 : 65536;
		while(nc < need)
			nc *= 2;
		byte *p = (byte *)realloc(ptr, (size_t)nc);
		if(!p)
			return false;
		ptr = p;
		cap = nc;
		return true;
	}

public:
	WICMemStream()                  { ptr = NULL; cap = size = pos = 0; refs = 1; }
	~WICMemStream()                 { free(ptr); }

	const byte *Ptr() const         { return ptr; }
	int64       Size() const       { return size; }

	// IUnknown
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv)
	{
		if(!ppv)
			return E_POINTER;
		if(IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, IID_IStream) ||
		   IsEqualGUID(riid, IID_ISequentialStream)) {
			*ppv = (IStream *)this;
			AddRef();
			return S_OK;
		}
		*ppv = NULL;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef()          { return (ULONG)++refs; }
	ULONG STDMETHODCALLTYPE Release()         { LONG r = --refs; if(!r) delete this; return (ULONG)r; }

	// ISequentialStream
	HRESULT STDMETHODCALLTYPE Read(void *pv, ULONG cb, ULONG *pcbRead)
	{
		if(!pv)
			return E_POINTER;
		int64 avail = size - pos;
		if(avail < 0)
			avail = 0;
		int64 n = min<int64>(avail, (int64)cb);
		if(n > 0)
			memcpy(pv, ptr + pos, (size_t)n);
		pos += n;
		if(pcbRead)
			*pcbRead = (ULONG)n;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE Write(const void *pv, ULONG cb, ULONG *pcbWritten)
	{
		if(cb && !pv)
			return E_POINTER;
		if(cb) {
			if(!Grow(pos + (int64)cb))
				return STG_E_MEDIUMFULL;
			memcpy(ptr + pos, pv, cb);
			pos += cb;
			if(pos > size)
				size = pos;
		}
		if(pcbWritten)
			*pcbWritten = cb;
		return S_OK;
	}

	// IStream
	HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER dlibMove, DWORD dwOrigin, ULARGE_INTEGER *plibNewPosition)
	{
		int64 npos = pos;
		switch(dwOrigin) {
		case STREAM_SEEK_SET: npos = dlibMove.QuadPart; break;
		case STREAM_SEEK_CUR: npos = pos + dlibMove.QuadPart; break;
		case STREAM_SEEK_END: npos = size + dlibMove.QuadPart; break;
		default: return STG_E_INVALIDFUNCTION;
		}
		if(npos < 0)
			return STG_E_INVALIDSEEK;
		pos = npos;
		if(plibNewPosition)
			plibNewPosition->QuadPart = (ULONGLONG)pos;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER libNewSize)
	{
		int64 ns = (int64)libNewSize.QuadPart;
		if(ns < 0)
			return E_FAIL;
		if(ns > size) {
			if(!Grow(ns))
				return STG_E_MEDIUMFULL;
			memset(ptr + size, 0, (size_t)(ns - size));
		}
		size = ns;
		if(pos > size)
			pos = size;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE CopyTo(IStream *, ULARGE_INTEGER, ULARGE_INTEGER *, ULARGE_INTEGER *)
	{
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE Commit(DWORD)        { return S_OK; }
	HRESULT STDMETHODCALLTYPE Revert()              { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD)
	{
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD)
	{
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE Stat(STATSTG *pstatstg, DWORD)
	{
		if(!pstatstg)
			return E_POINTER;
		memset(pstatstg, 0, sizeof(STATSTG));
		pstatstg->type = STGTY_STREAM;
		pstatstg->cbSize.QuadPart = (ULONGLONG)size;
		pstatstg->grfMode = STGM_READWRITE;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE Clone(IStream **)     { return E_NOTIMPL; }
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// Metadata helper - reads an integer property through WIC's query reader.
// Missing properties are a normal situation (e.g. no graphic control
// extension in a GIF), in which case the default is returned.

static int sWICMetaInt(IWICMetadataQueryReader *q, const wchar_t *expr, int defval)
{
	PROPVARIANT v;
	PropVariantInit(&v);
	HRESULT hr = q->GetMetadataByName(expr, &v);
	if(FAILED(hr)) {
		WICINFO(String() << "metamiss(" << WString(expr).ToString() << "); ");
		return defval;
	}
	int r = defval;
	switch(v.vt) {
	case VT_UI1: r = v.bVal; break;
	case VT_UI2: r = v.uiVal; break;
	case VT_UI4: r = v.ulVal; break;
	case VT_I2:  r = v.iVal; break;
	case VT_I4:  r = v.lVal; break;
	}
	PropVariantClear(&v);
	return r;
}

// Compose an (ASCII) metadata query path into a plain wide buffer. Never
// route query strings through U++ String/WString conversions here: on this
// codebase's Windows builds, literal/buffer-composed paths reach WIC intact
// while String->WString-composed ones silently fail inside
// GetMetadataByName (isolated empirically; cause still to be determined).
static void sWICWidePath(const String& s, wchar_t *out, int cap)
{
	int n = 0;
	for(const char *p = ~s, *e = p + s.GetLength(); p < e && n + 1 < cap; p++)
		*out++ = (wchar_t)(byte)*p;
	*out = 0;
}

// Sanity limit for decompressed size: geo imaging may handle very large
// rasters, so allow up to 4 GB of decoded RGBA data (1 gigapixel); anything
// larger is rejected before any big allocation happens.
static const int64 WIC_MAX_DECODE_BYTES = INT64_C(4) * 1024 * 1024 * 1024;

////////////////////////////////////////////////////////////////////////////////////////////////////
// GeoTIFF tag numbers (unregistered private IFD tags).
static const word WIC_TIF_ModelPixelScale   = 33550;
static const word WIC_TIF_IntergraphMatrix  = 33920;
static const word WIC_TIF_ModelTiepoint      = 33922;
static const word WIC_TIF_ModelTransform     = 34264;
static const word WIC_TIF_GeoKeyDirectory    = 34735;
static const word WIC_TIF_GeoDoubleParams   = 34736;
static const word WIC_TIF_GeoAsciiParams    = 34737;
static const word WIC_TIF_GDALMetadata      = 42112;
static const word WIC_TIF_GDALNoData        = 42113;
static const word WIC_TIF_RPCCoefficient    = 50844;

// GeoTIFF geokey directory entry constants (same numbering as plugin/tif).
static const int  WIC_GK_RasterTypeGeoKey    = 1025;
static const int  WIC_GK_GeographicTypeGeoKey = 2048;
static const int  WIC_GK_ProjectedCSTypeGeoKey = 3072;

// Value -> ValueArray extraction for the compound type. Value::Get<ValueArray>()
// routes through Value::To<T>(), which asserts on VALUEARRAY_V/VALUEMAP_V in
// debug builds (Core/Value.hpp: compound types must use their converting
// constructors instead). Guarded: a Value that is not a ValueArray maps to
// an empty one, so hostile/malformed payloads keep working instead of
// throwing ValueTypeError.
static ValueArray WicAsValueArray(const Value& v)
{
	return v.GetType() == VALUEARRAY_V ? ValueArray(v) : ValueArray();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WICRaster::Data - multi-frame WIC decoder; serves the active page's rows
// as 32bppBGRA (= U++ RGBA layout on Windows).

class WICRaster::Data {
public:
	struct PageInfo {
		Rect  rect;      // placement of the frame (GIF subimages), full frame otherwise
		int   delay;     // delay in 1/100 sec (GIF)
		int   disposal;  // disposal method (GIF)
	};

	IWICBitmapDecoder *dec;
	IStream           *pis;     // decoder reads pixel data lazily from this
	                             // stream - it must outlive dec (paging)
	HGLOBAL            hg;      // backing store of pis, freed with it

	Data() { dec = NULL; pis = NULL; hg = NULL; page_count = 0; page_index = 0; alpha = false; md_loaded = false; ifd_parsed = false; Zero(cont); aspect = 0; ibpp = 0; dots = Size(0, 0); fpf = GUID_WICPixelFormatDontCare; }
	int                page_count;
	int                page_index;
	Array<PageInfo>    pages;
	Size               size;
	Buffer<RGBA>       pix;
	RasterFormat       fmt;
	bool               alpha;

	bool Create(Stream& stream);
	bool DecodeFrame(int page);
	
	bool WicGeoLookup(const String& id, Value& out) const;
	bool WicPageKeyLookup(const String& id, Value& out) const;
	bool WicRawTagLookup(const String& id, Value& out) const;
	bool WicJpegFriendlyLookup(const String& id, Value& out) const;
	bool WicExifVocabLookup(const String& id, Value& out);

	VectorMap<String, Value> md;      // cached per-page metadata
	bool                     md_loaded;
	bool                     ifd_parsed;
	WicIFDParser             ifd;      // parsed TIFF IFD chain (empty for non-TIFF)
	String                   raw;      // TIFF: whole-file bytes, for our own IFD parser
	GUID                     cont;     // container format (JPEG "orientation" key)
	Vector<RGBA>             pal;      // palette of the active page (indexed sources)
	int                      aspect;   // GIF: aspect ratio * 1000, 0 = undefined
	int                      ibpp;     // indexed bit depth of the active page (0 = not indexed)
	Size                     dots;     // DPI-derived dot size of the active page (0,0 = none)
	GUID                     fpf;      // native WIC pixel format of the active page (GetInfo bpp)

	bool LoadFrameMeta(int page);     // fills 'md' with contract ids (task 47f)
	
	~Data()
	{
		if(dec)
			dec->Release();
		if(pis)
			pis->Release();
		if(hg)
			GlobalFree(hg);
	}
};

bool WICRaster::Data::Create(Stream& stream)
{
	String data = LoadStream(stream);

	if(data.IsEmpty()) {
		WICTRACE("decode_empty", E_ABORT);
		return false;
	}

	WICGuard& w = WIC();
	if(!w.factory) {
		WICTRACE("decode_no_factory", E_FAIL);
		return false;
	}
	WICINFO(String() << "trydecode(" << data.GetCount() << "); ");

	IStream *pis = NULL;
	HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)data.GetCount());
	if(!hg)
		return false;
	{
		void *pv = GlobalLock(hg);
		if(!pv) {
			GlobalFree(hg);
			return false;
		}
		memcpy(pv, ~data, (size_t)data.GetCount());
		GlobalUnlock(hg);
	}
	HRESULT hr = CreateStreamOnHGlobal(hg, FALSE, &pis);
	if(FAILED(hr)) {
		GlobalFree(hg);
		return false;
	}

	bool ok = false;
	// Store the stream lifetime in the members: the WIC decoder reads
	// pixel data lazily on SeekPage, so the backing stream must outlive
	// dec. Both are released in ~Data. (Locals deliberately reused for
	// creation; no shadowing resets here.)
	this->pis = pis;
	this->hg = hg;
	dec = NULL;
	HRESULT dhr = w->CreateDecoderFromStream(pis, NULL, WICDecodeMetadataCacheOnDemand, &dec);
	if(FAILED(dhr))
		WICTRACE("createdecoder", dhr);
	if(SUCCEEDED(dhr)) {
		GUID container;
		HRESULT chr = dec->GetContainerFormat(&container);
		if(FAILED(chr))
			WICTRACE("containerformat", chr);
		if(SUCCEEDED(chr))
			cont = container;   // remembered for format-specific friendly keys
		if(SUCCEEDED(chr) &&
		   (IsEqualGUID(container, GUID_ContainerFormatPng) ||
		    IsEqualGUID(container, GUID_ContainerFormatJpeg) ||
		    IsEqualGUID(container, GUID_ContainerFormatTiff) ||
		    IsEqualGUID(container, GUID_ContainerFormatBmp) ||
		    IsEqualGUID(container, GUID_ContainerFormatGif))) {
		        
	        if(IsEqualGUID(container, GUID_ContainerFormatTiff)) {
				raw = data;   // keep the bytes for our own IFD parser (metadata)
				ifd_parsed = ifd.Parse(raw);
			}
	        
			UINT fc = 0;
			HRESULT ghr = dec->GetFrameCount(&fc);
			if(FAILED(ghr))
				WICTRACE("getframecount", ghr);
			if(fc == 0)
				WICTRACE("nopages", E_FAIL);
			if(SUCCEEDED(ghr) && fc > 0 && fc <= 0xFFFF) {
				page_count = (int)fc;

				bool isgif = IsEqualGUID(container, GUID_ContainerFormatGif);

				// GIF aspect ratio (aspect * 1000, 0 = undefined): WIC never
				// surfaces the logical screen descriptor's raw aspect byte,
				// so read it straight from the header, exactly like GIFRaster
				// does ((raw + 15) * 125) >> 3.
				if(isgif && data.GetCount() >= 13) {
					int raw_aspect = (byte)data[12];
					aspect = raw_aspect ? ((raw_aspect + 15) * 125) >> 3 : 0;
				}

				for(UINT i = 0; i < fc; i++) {
					PageInfo& pg = pages.Add();
					pg.rect = Rect(0, 0, 0, 0);
					pg.delay = 0;
					pg.disposal = 0;

					IWICBitmapFrameDecode *frame = NULL;
					HRESULT fhr = dec->GetFrame(i, &frame);
					if(FAILED(fhr)) {
						WICTRACE("enumframe", fhr);
						pages.Drop();
						continue;
					}
					UINT cw = 0, ch = 0;
					if(SUCCEEDED(frame->GetSize(&cw, &ch)) && cw > 0 && ch > 0 &&
					   cw <= 0xFFFF && ch <= 0xFFFF) {
						int x = 0, y = 0;

						IWICMetadataQueryReader *q = NULL;
						HRESULT qhr = frame->GetMetadataQueryReader(&q);
						if(FAILED(qhr))
							// No metadata blocks in this frame (common for
							// WIC-encoded single-frame files) - safe defaults
							// apply. Not an error.
							WICINFO(String() << "metareader=0x" << FormatIntHex((dword)((int)qhr & 0xffffffff)) << "; ");
						if(SUCCEEDED(qhr)) {
							// GIF frames are subimages placed at Left/Top with
							// per-frame timing in the graphic control extension.
							// Properties may legitimately be missing - defaults
							// are harmless.
							if(isgif) {
								x = sWICMetaInt(q, L"/imgdesc/Left", 0);
								y = sWICMetaInt(q, L"/imgdesc/Top", 0);
								pg.delay = sWICMetaInt(q, L"/grctlext/Delay",
									sWICMetaInt(q, L"/imgdesc/grctlext/Delay", 0));
								pg.disposal = sWICMetaInt(q, L"/grctlext/Disposal",
									sWICMetaInt(q, L"/imgdesc/grctlext/DisposalMethod", 0));
							}
							q->Release();
						}
						pg.rect = Rect(x, y, x + (int)cw, y + (int)ch);
					}
					frame->Release();
				}

				if(pages.GetCount())
					ok = DecodeFrame(0); // decode the first page eagerly
			}
		}
	}
	// pis and hg are intentionally NOT released here: the WIC decoder reads
	// pixel data lazily on SeekPage, so the stream must outlive dec.
	// They are released in ~Data.

	if(!ok) {
		pix.Clear();
		pages.Clear();
		page_count = 0;
		if(dec) {
			dec->Release();
			dec = NULL;
		}
	}

	return ok;
}

bool WICRaster::Data::DecodeFrame(int page)
{
	pal.Clear();   // per-page: only indexed pages populate it below
	WICGuard& w = WIC();
	if(!w.factory || !dec || page < 0 || page >= page_count)
		return false;

	IWICBitmapFrameDecode *frame = NULL;
	HRESULT hr = dec->GetFrame(page, &frame);
	if(FAILED(hr)) {
		WICTRACE("getframe", hr);
		return false;
	}

	bool ok = false;

	UINT cw = 0, ch = 0;
	HRESULT shr = frame->GetSize(&cw, &ch);
	if(FAILED(shr))
		WICTRACE("framesize", shr);
	if(SUCCEEDED(shr) && cw > 0 && ch > 0 &&
	   cw <= 0xFFFF && ch <= 0xFFFF &&
	   (int64)cw * (int64)ch * 4 <= WIC_MAX_DECODE_BYTES) {
		size = Size(cw, ch);
		page_index = page;

		// DPI of this page: WIC exposes the container's resolution (PNG pHYs,
		// JPEG density, TIFF X/YResolution, BMP ppm) as DPI. Task 45 contract
		// (user decision, the trad convention): a file without resolution
		// info reports dots 0x0 - NO pixel-size fallback. WIC's bare 96/96
		// default is treated as "none"; note a file explicitly storing 96
		// DPI is indistinguishable from the default (documented limitation,
		// same ambiguity existed under the old dots==size convention).
		{
			double dpi_x = 0, dpi_y = 0;
			if(SUCCEEDED(frame->GetResolution(&dpi_x, &dpi_y))
			   && dpi_x > 0 && dpi_y > 0
			   && !(dpi_x == 96 && dpi_y == 96))
				dots = Size(fround(cw * 600.0 / dpi_x), fround(ch * 600.0 / dpi_y));
			else
				dots = Size(0, 0);
		}

		GUID fpf = GUID_WICPixelFormatDontCare;
		HRESULT ffhr = frame->GetPixelFormat(&fpf);
		if(FAILED(ffhr))
			WICTRACE("framepixfmt", ffhr);
		this->fpf = fpf;   // native format of this page (GetInfo reports its bpp)
		int bpp = 0;
		if(SUCCEEDED(ffhr)) {
			if(IsEqualGUID(fpf, GUID_WICPixelFormat8bppIndexed))      bpp = 8;
			else if(IsEqualGUID(fpf, GUID_WICPixelFormat4bppIndexed)) bpp = 4;
			else if(IsEqualGUID(fpf, GUID_WICPixelFormat2bppIndexed)) bpp = 2;
			else if(IsEqualGUID(fpf, GUID_WICPixelFormat1bppIndexed)) bpp = 1;
		}
		ibpp = bpp;   // indexed bit depth of this page (0 = not indexed)

		if(bpp) {
			// Indexed source: decode the index plane and map through the
			// frame palette ourselves. The IWICFormatConverter path yields
			// S_OK with all-black output for indexed GIF frames; manual
			// mapping is deterministic and also exposes the raw indices
			// for diagnostics.
			IWICPalette *spal = NULL;
			if(SUCCEEDED(w->CreatePalette(&spal))) {
				HRESULT phr = frame->CopyPalette(spal);
				if(SUCCEEDED(phr)) {
					UINT nc = 0;
					spal->GetColorCount(&nc);
					Buffer<WICColor> cols(max<int>((int)nc, 1));
					UINT got = 0;
					if(nc)
						spal->GetColors(nc, ~cols, &got);
					int stride = (size.cx * bpp + 7) / 8;
					int total = stride * size.cy;
					Buffer<byte> raw(max(total, 1));
					hr = frame->CopyPixels(NULL, stride, total, ~raw);
					ok = SUCCEEDED(hr);
					if(FAILED(hr))
						WICTRACE("rawcopypixels", hr);
				if(ok) {
					WICINFO(String() << "idx[" << (int)raw[0] << ".." << (int)raw[total - 1]
					               << "] " << bpp << "bpp/" << (int)got << "pal; ");
						pix.Alloc(size.cx * size.cy);
						int mask = (1 << bpp) - 1;
						for(int y = 0; y < size.cy; y++) {
							const byte *srow = ~raw + y * stride;
							RGBA *drow = ~pix + y * size.cx;
							for(int x = 0; x < size.cx; x++) {
								int shift = 8 - bpp - ((x * bpp) & 7);
								int idx = (srow[(x * bpp) >> 3] >> shift) & mask;
								int npal = min<int>((int)got, (int)nc);   // hostile codec may over-report GetColors
								dword c = idx < npal ? cols[idx] : 0xFF000000;
								drow[x].r = byte((c >> 16) & 0xFF);
								drow[x].g = byte((c >> 8) & 0xFF);
								drow[x].b = byte(c & 0xFF);
								drow[x].a = byte((c >> 24) & 0xFF);
							}
						}
						// Remember the palette: GetPalette()/GetPaletteCount()
						// mirror what plugin/png and plugin/gif expose for
						// indexed sources. WICColor is COLORREF-layout
						// 0xAABBGGRR = {b,g,r,a} bytes.
						pal.SetCount(min<int>((int)got, (int)nc));   // clamp: hostile codec may over-report
						for(int ci = 0; ci < min<int>((int)got, (int)nc); ci++) {
							dword wc = cols[ci];
							pal[ci].b = byte(wc & 0xFF);
							pal[ci].g = byte((wc >> 8) & 0xFF);
							pal[ci].r = byte((wc >> 16) & 0xFF);
							pal[ci].a = byte((wc >> 24) & 0xFF);
						}
					}
				}
				else
					WICTRACE("framepal", phr);
				spal->Release();
			}
			else
				WICTRACE("nopalfac", E_FAIL);
			fmt.SetRGBA();
		}
		else {
			// Non-indexed source: converter path (as before, no palette
			// involved - the earlier palette passing is irrelevant for a
			// non-indexed destination).
			IWICFormatConverter *conv = NULL;
			IWICBitmapSource *src = frame;
			if(SUCCEEDED(w->CreateFormatConverter(&conv))) {
				HRESULT chr = conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
				                              WICBitmapDitherTypeNone, NULL,
				                              0, WICBitmapPaletteTypeCustom);
				if(SUCCEEDED(chr))
					src = conv;
				else {
					WICTRACE("convinit", chr);
					conv->Release();
				}
			}
			else
				WICTRACE("noconv", E_FAIL);

			pix.Alloc(size.cx * size.cy);
			memset(~pix, 0, sizeof(RGBA) * size.cx * size.cy); // zero-fill: distinguishes 'copy failed' from 'decoded black'
			hr = src->CopyPixels(NULL, size.cx * 4, (UINT)size.cx * size.cy * 4,
			                     (BYTE *)~pix);
			ok = SUCCEEDED(hr);
			if(FAILED(hr))
				WICTRACE("copypixels", hr);

			fmt.SetRGBA();

			if(src == conv)
				conv->Release();
		}

		if(ok) {
			alpha = false;
			for(const RGBA *p = ~pix, *e = p + size.cx * size.cy; p < e; p++)
				if(p->a != 255) {
					alpha = true;
					break;
				}
			// U++ line convention is PREMULTIPLIED alpha (ImageBuffer docs;
			// every traditional plugin delivers premultiplied RGBA - see
			// plugin/png's SetRGBAStraight + RasterFormat::Read pipeline and
			// its Premultiply() on palettes). WIC hands us STRAIGHT BGRA
			// (32bppBGRA is straight; WIC's own alpha-premultiply formats
			// are not exposed by the frame decoder). fmt below declares the
			// buffer as already-premultiplied RGBA (fast path: Line::
			// MakeRGBA returns the raw pointer untouched), so the conversion
			// to the U++ convention must happen HERE, in place, on decoded
			// frames that actually carry alpha. Premultiply(t, s, len) is U++
			// 's own routine - bit-identical rounding to what consumers of
			// plugin/png get, so parity holds on every pixel value.
			// Opaque frames (the overwhelming majority) skip this loop.
			if(alpha)
				Premultiply(~pix, ~pix, (size_t)size.cx * size.cy);
		}
	}

	frame->Release();

	if(!ok)
		pix.Clear();

	return ok;
}

// PROPVARIANT -> U++ Value conversion shared by the metadata readers.
static Value sPropToValue(const PROPVARIANT& v)
{
	switch(v.vt) {
	case VT_I1:  return (int)v.cVal;
	case VT_I2:  return (int)v.iVal;
	case VT_UI1: case VT_UI2: return (int)v.uiVal;
	case VT_I4:  return (int)v.lVal;
	case VT_UI4: return (int)v.ulVal;
	case VT_I8:  return Value((int64)v.hVal.QuadPart);
	case VT_UI8: return Value((int64)v.uhVal.QuadPart);   // packed EXIF rational
	case VT_R4:  return (double)v.fltVal;
	case VT_R8:  return (double)v.dblVal;
	case VT_BOOL: return v.boolVal ? 1 : 0;
	case VT_LPSTR:  return String(v.pszVal);
	case VT_LPWSTR: return WString(v.pwszVal).ToString();
	case VT_VECTOR | VT_I1:
	case VT_VECTOR | VT_UI1:
	case VT_VECTOR | VT_I2:
	case VT_VECTOR | VT_UI2:
	case VT_VECTOR | VT_I4:
	case VT_VECTOR | VT_UI4:
	case VT_VECTOR | VT_R4:
	case VT_VECTOR | VT_R8:
	case VT_VECTOR | VT_LPSTR:
	case VT_VECTOR | VT_LPWSTR: break;
	default: return Value();
	}
	// Vector payloads (union field name follows the element type):
	Vector<Value> va;
	ULONG n = v.cadbl.cElems;   // cElems layout is identical for all CA* unions
	switch(v.vt & ~VT_VECTOR) {
	case VT_I1:  for(ULONG i = 0; i < n; i++) va.Add((int)v.cac.pElems[i]); break;
	case VT_UI1: for(ULONG i = 0; i < n; i++) va.Add((int)v.caub.pElems[i]); break;
	case VT_I2:  for(ULONG i = 0; i < n; i++) va.Add((int)v.cai.pElems[i]); break;
	case VT_UI2: for(ULONG i = 0; i < n; i++) va.Add((int)v.caui.pElems[i]); break;
	case VT_I4:  for(ULONG i = 0; i < n; i++) va.Add((int)v.cal.pElems[i]); break;
	case VT_UI4: for(ULONG i = 0; i < n; i++) va.Add((int)v.caul.pElems[i]); break;
	case VT_I8:  for(ULONG i = 0; i < n; i++) va.Add((int64)v.cah.pElems[i].QuadPart); break;
	case VT_UI8: for(ULONG i = 0; i < n; i++) va.Add((int64)v.cauh.pElems[i].QuadPart); break;   // packed rationals
	case VT_R4:  for(ULONG i = 0; i < n; i++) va.Add((double)v.caflt.pElems[i]); break;
	case VT_R8:  for(ULONG i = 0; i < n; i++) va.Add(v.cadbl.pElems[i]); break;
	case VT_LPSTR:  for(ULONG i = 0; i < n; i++) va.Add(String(v.calpstr.pElems[i])); break;
	case VT_LPWSTR: for(ULONG i = 0; i < n; i++) va.Add(WString(v.calpwstr.pElems[i]).ToString()); break;
	}
	return Value(va);
}

// Acquire a metadata query reader; frame-level first, container-level as
// fallback (the WIC TIFF handler keeps the IFD chain at container scope,
// while GIF/EXIF live at frame scope).
static IWICMetadataQueryReader *sQueryReader(IWICBitmapDecoder *dec,
                                             IWICBitmapFrameDecode *frame, int page)
{
	IWICMetadataQueryReader *q = NULL;
	if(frame && SUCCEEDED(frame->GetMetadataQueryReader(&q)))
		return q;
	if(dec && page >= 0 && SUCCEEDED(dec->GetMetadataQueryReader(&q)))
		return q;
	return NULL;
}

// Task 47f: contract value shaping for EXIF/GPS vocabulary entries.
// Packed rationals (VT_UI8: num low32 | den high32 - the empirically
// verified 300/1 = 0x000000010000012C layout) expand to the RAW flat
// {num, den, ...} contract; ints map to int; strings to String; other
// vector forms route through sPropToValue.
static Value sVocabValue(const PROPVARIANT& v)
{
	switch(v.vt) {
	case VT_I1:  return Value((int)v.cVal);
	case VT_UI1: return Value((int)v.bVal);
	case VT_I2:  return Value((int)v.iVal);
	case VT_UI2: return Value((int)v.uiVal);
	case VT_I4:  return Value((int)v.lVal);
	case VT_UI4: return Value((int)v.ulVal);
	case VT_UI8: {
		// Packed rational -> raw {num, den}.
		int64 p = (int64)v.uhVal.QuadPart;
		ValueArray va;
		va.Add((int)(p & 0xFFFFFFFFLL));
		va.Add((int)(p >> 32));
		return Value(va);
	}
	case VT_VECTOR | VT_UI8: {
		// Packed rational ARRAY -> flat {n1, d1, n2, d2, ...}.
		ULONG n = v.cauh.cElems;
		ValueArray va;
		for(ULONG i = 0; i < n; i++) {
			int64 p = (int64)v.cauh.pElems[i].QuadPart;
			va.Add((int)(p & 0xFFFFFFFFLL));
			va.Add((int)(p >> 32));
		}
		return Value(va);
	}
	case VT_LPSTR:  return Value(String(v.pszVal));
	case VT_LPWSTR: return Value(WString(v.pwszVal).ToString());
	default:        return sPropToValue(v);
	}
}

bool WICRaster::Data::LoadFrameMeta(int page)
{
	md.Clear();
	if(!dec || page < 0 || page >= page_count)
		return false;
	IWICBitmapFrameDecode *frame = NULL;
	if(FAILED(dec->GetFrame(page, &frame)))
		return false;
	IWICMetadataQueryReader *q = sQueryReader(dec, frame, page);
	frame->Release();
	if(!q)
		return false;
	// Task 47f (full retirement): 'md' holds ONLY contract ids - the
	// native-path forms WIC's enumerator yields are never registered.
	// Run-2 trace verdict: BOTH block spellings -> E_NOTIMPL (0x80004005):
	// the JPEG decoder's query reader does not hand out nested block
	// readers at any depth. Full LEAF PATH queries DO resolve (the 47e
	// lookups prove it), so 'md' is synthesized by PROBING the standard
	// EXIF/GPS tag universe against the leaf paths: every tag that
	// answers becomes a contract id with a contract-shaped value
	// (sVocabValue). Enumeration is a subset of lookup by construction.
	static const word kExifProbe[] = {
		0x829A, 0x829D, 0x8822, 0x8824, 0x8827, 0x8830, 0x8832,
		0x9000, 0x9003, 0x9004, 0x9101, 0x9102,
		0x9201, 0x9202, 0x9203, 0x9204, 0x9205, 0x9206, 0x9207,
		0x9208, 0x9209, 0x920A,
		0x927C, 0x9286, 0x9290, 0x9291, 0x9292,
		0xA000, 0xA001, 0xA002, 0xA003, 0xA004, 0xA005,
		0xA20B, 0xA20E, 0xA20F, 0xA210, 0xA215, 0xA217,
		0xA300, 0xA301, 0xA302, 0xA401, 0xA402, 0xA403, 0xA404,
		0xA405, 0xA406, 0xA407, 0xA408, 0xA409, 0xA40A, 0xA40C,
		0xA420, 0xA430, 0xA431, 0xA432, 0xA433, 0xA434, 0xA435,
	};
	auto Probe = [&](const wchar_t *base, dword tag) -> Value {
		// Leaf path composed into a plain wide buffer (literal-path
		// rule; the same manual accumulation pattern as WicExifVocabLookup).
		// NOTE: the {ushort=N} grammar always takes the tag in DECIMAL
		// (47e proof: 0x9003 resolves as {ushort=36867}) - the hex flag
		// below concerns only the exif:<hex> KEY spelling, never the path.
		wchar_t path[72];
		lstrcpynW(path, base, 72);
		wchar_t digits[8];
		int nd = 0;
		dword t = tag;
		do { digits[nd++] = wchar_t(L'0' + (t % 10)); t /= 10; }
		while(t);
		for(int i = nd - 1; i >= 0; i--) {
			int cl = (int)wcslen(path);
			if(cl + 2 >= 72)
				return Value();
			path[cl] = digits[i];
			path[cl + 1] = 0;
		}
		int cl = (int)wcslen(path);
		if(cl + 2 >= 72)
			return Value();
		path[cl] = L'}';
		path[cl + 1] = 0;
		PROPVARIANT v;
		PropVariantInit(&v);
		if(FAILED(q->GetMetadataByName((LPCWSTR)path, &v))) {
			PropVariantClear(&v);
			return Value();   // absent - the normal case, keep probing
		}
		Value val = sVocabValue(v);
		PropVariantClear(&v);
		return val;
	};
	for(int xi = 0; xi < (int)(sizeof(kExifProbe) / sizeof(kExifProbe[0]));
	    xi++) {
		word tag = kExifProbe[xi];
		Value val = Probe(L"/app1/ifd/exif/{ushort=", tag);
		if(!val.IsNull()) {
			// Hex id without leading zeros (plugin/jpg 47c shape).
			String key = "exif:";
			static const char *hx = "0123456789abcdef";
			int hi = 3;
			while(hi > 0 && ((tag >> (hi * 4)) & 15) == 0)
				hi--;
			for(int ni = hi; ni >= 0; ni--)
				key.Cat(hx[(tag >> (ni * 4)) & 15]);
			md.GetAdd(key) = val;
		}
	}
	for(word gtag = 0; gtag <= 30; gtag++) {
		Value val = Probe(L"/app1/ifd/gps/{ushort=", gtag);
		if(!val.IsNull())
			md.GetAdd("gps:" + AsString((int)gtag)) = val;
	}
	q->Release();
	return md.GetCount() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WICRaster

// GeoTIFF friendly-key lookup, plugin/tif-compatible namespace: "epsg",
// "GK<n>" (one per geokey), "geo_matrix", "nodata". Derivation follows the
// same scheme as tifupp.cpp's TIFRaster: EPSG from geokeys 2048/3072,
// GK<n> values resolved through GeoAsciiParams / GeoDoubleParams by the
// key's location offset (raw offset semantics, matching plugin/tif).
bool WICRaster::Data::WicGeoLookup(const String& id, Value& out) const
{
	if(!ifd_parsed)
		return false;
	int pi = page_index < ifd.ifds.GetCount() ? page_index : 0;
	const WicIFDTag *gkd = ifd.Find(pi, WIC_TIF_GeoKeyDirectory);

	if(id == "epsg") {
		if(gkd && gkd->type == 3 && gkd->count >= 4 && (gkd->count % 4) == 0) {
			ValueArray kv = WicAsValueArray(gkd->value);
			for(int i = 4; i + 3 < kv.GetCount(); i += 4) {
				int key = (int)kv[i];
				int loc = (int)kv[i + 1];
				int off = (int)kv[i + 3];
				if((key == WIC_GK_GeographicTypeGeoKey || key == WIC_GK_ProjectedCSTypeGeoKey) && loc == 0) {
					out = off;
					return true;
				}
			}
		}
		return false;
	}

	if(id == "geo_matrix") {
		// 6-element affine [x0,xx,xy,y0,yx,yy], exactly like plugin/tif:
		// orientation-normalized (tag 274), half-pixel-corrected when the
		// raster type geokey says RasterPixelIsPoint (1025 = 2), derived
		// from ModelTransformation (preferred) or TiePoint+PixelScale.
		const WicIFDTag *mt = ifd.Find(pi, WIC_TIF_ModelTransform);
		const WicIFDTag *tp = ifd.Find(pi, WIC_TIF_ModelTiepoint);
		const WicIFDTag *ps = ifd.Find(pi, WIC_TIF_ModelPixelScale);
		if(!mt && !(tp && ps))
			return false;
		if((mt && !(mt->type == 12 && mt->count == 16)) ||
		   (tp && ps && !(tp->type == 12 && ps->type == 12 && tp->count >= 6 && ps->count >= 3)))
			return false;

		// Orientation (tag 274, default 1) and pixel-is-area (default true,
		// only DEM/DTM style files usually carry RasterPixelIsPoint).
		const WicIFDTag *ort = ifd.Find(pi, 274);
		int orientation = 1;
		if(ort && ort->count == 1)
			orientation = (int)ort->value;
		bool pixel_is_area = true;
		if(gkd && gkd->type == 3 && gkd->count >= 4 && (gkd->count % 4) == 0) {
			ValueArray kv = WicAsValueArray(gkd->value);
			for(int i = 4; i + 3 < kv.GetCount(); i += 4)
				if((int)kv[i] == 1025) {   // GTRasterTypeGeoKey
					pixel_is_area = (int)kv[i + 3] == 1;   // RasterPixelIsArea
					break;
				}
		}

		double gm[6] = { 0, 1, 0, 0, 0, 1 };
		if(mt) {
			// ModelTransformation is a 4x4 stored row-major; the 2D part
			// lives in elements [0],[1],[4],[5] with translations [3],[7]
			// (tif reads the same layout as data[3],data[0],data[1]...).
			ValueArray mv = WicAsValueArray(mt->value);
			gm[0] = (double)mv[3];
			gm[1] = (double)mv[0];
			gm[2] = (double)mv[1];
			gm[3] = (double)mv[7];
			gm[4] = (double)mv[4];
			gm[5] = (double)mv[5];
		}
		else {
			ValueArray tv = WicAsValueArray(tp->value);
			ValueArray sv = WicAsValueArray(ps->value);
			double dx = (double)sv[0];
			double dy = -abs((double)sv[1]);
			gm[0] = (double)tv[3] - (double)tv[0] * dx;
			gm[1] = dx;
			gm[2] = 0;
			gm[3] = (double)tv[4] - (double)tv[1] * dy;
			gm[4] = 0;
			gm[5] = dy;
		}

		// Half-pixel correction for RasterPixelIsPoint (mirrors tif).
		if(!pixel_is_area) {
			gm[0] -= gm[1] * 0.5 + gm[2] * 0.5;
			gm[3] -= gm[4] * 0.5 + gm[5] * 0.5;
		}
		// Orientation normalization: >=5 swaps the axes first...
		if(orientation >= 5) {
			Swap(gm[1], gm[2]);
			Swap(gm[4], gm[5]);
		}
		// ...then mirror/rotate like tif's AdjustMatrixOrientation.
		switch(orientation) {
		case 2: gm[0] += gm[1] * size.cx; gm[3] += gm[4] * size.cx; gm[1] = -gm[1]; gm[4] = -gm[4]; break;
		case 3: gm[0] += gm[1] * size.cx + gm[2] * size.cy; gm[3] += gm[4] * size.cx + gm[5] * size.cy;
		        gm[1] = -gm[1]; gm[4] = -gm[4]; gm[2] = -gm[2]; gm[5] = -gm[5]; break;
		case 4: gm[0] += gm[2] * size.cy; gm[3] += gm[5] * size.cy; gm[2] = -gm[2]; gm[5] = -gm[5]; break;
		case 6: gm[0] += gm[1] * size.cy; gm[3] += gm[4] * size.cy;
		        gm[1] = -gm[1]; gm[4] = -gm[4]; break;
		case 7: gm[0] += gm[1] * size.cy + gm[2] * size.cx; gm[3] += gm[4] * size.cy + gm[5] * size.cx;
		        gm[1] = -gm[1]; gm[4] = -gm[4]; gm[2] = -gm[2]; gm[5] = -gm[5]; break;
		case 8: gm[0] += gm[2] * size.cx; gm[3] += gm[5] * size.cx;
		        gm[2] = -gm[2]; gm[5] = -gm[5]; break;
		}

		ValueArray m;
		for(int i = 0; i < 6; i++)
			m.Add(gm[i]);
		out = Value(m);
		return true;
	}

	if(id == "nodata") {
		const WicIFDTag *nd = ifd.Find(pi, WIC_TIF_GDALNoData);
		if(nd && nd->type == 2) {
			out = nd->value;
			return true;
		}
		return false;
	}

	if(id.StartsWith("GK") && gkd && gkd->type == 3 && gkd->count >= 4 && (gkd->count % 4) == 0) {
		int want = ScanInt(id.Mid(2));
		if(want > 0) {
			ValueArray kv = WicAsValueArray(gkd->value);
			const WicIFDTag *gd = ifd.Find(pi, WIC_TIF_GeoDoubleParams);
			const WicIFDTag *ga = ifd.Find(pi, WIC_TIF_GeoAsciiParams);
			for(int i = 4; i + 3 < kv.GetCount(); i += 4) {
				if((int)kv[i] != want)
					continue;
				int loc = (int)kv[i + 1];
				int cnt = (int)kv[i + 2];
				int off = (int)kv[i + 3];
				if(loc == 0) {                      // inline SHORT value
					out = off;
					return true;
				}
				// GKD LOCATION-TAG ROUTING (task 24): the location field
				// names the tag holding the value - 34736 GeoDoubleParams
				// (off = index into the double array) or 34737 GeoAsciiParams
				// (off = offset into the ASCII string). Try the LOCATION the
				// entry specifies, not both in a fixed order: GK3082 in a
				// file with GeoAsciiParams present is a double (loc 34736)
				// and must not be looked up in ASCII first.
				if(loc == WIC_TIF_GeoDoubleParams) {
					if(gd && gd->type == 12) {      // index into GeoDoubleParams
						if(gd->count == 1) {        // single double: scalar Value
							if(off == 0) {
								out = gd->value;
								return true;
							}
							return false;
						}
						ValueArray dv = WicAsValueArray(gd->value);
						if(off >= 0 && off < dv.GetCount()) {
							out = dv[off];
							return true;
						}
					}
					return false;
				}
				if(loc == WIC_TIF_GeoAsciiParams) {
					if(ga && ga->type == 2) {       // offset into GeoAsciiParams
						String ascii = ga->value;
						if(off >= 0 && off + cnt <= ascii.GetCount()) {
							out = ascii.Mid(off, cnt);
							return true;
						}
					}
					return false;
				}
				// Unknown location: fall back to the old best-effort order
				// (ASCII then double) so quirky files still resolve.
				if(ga && ga->type == 2) {           // offset into GeoAsciiParams
					String ascii = ga->value;
					if(off >= 0 && off + cnt <= ascii.GetCount()) {
						out = ascii.Mid(off, cnt);
						return true;
					}
				}
				if(gd && gd->type == 12) {          // index into GeoDoubleParams
					if(gd->count == 1) {            // single double: scalar Value
						if(off == 0) {
							out = gd->value;
							return true;
						}
						return false;
					}
					ValueArray dv = WicAsValueArray(gd->value);
					if(off < dv.GetCount()) {
						out = dv[off];
						return true;
					}
				}
				return false;
			}
		}
		return false;
	}
	return false;
}

// Per-page friendly keys, matching the keys TIFRaster::Data sets on each
// SeekPage (plugin/tif/tifupp.cpp): BITSPERSAMPLE, SAMPLESPERPIXEL,
// PHOTOMETRIC, tiff_orientation. TIFF values come from our own IFD parser
// (tags 258, 277, 262, 274); JPEG orientation comes from the container's
// EXIF block via the WIC query system (tag 274 at /app1/ifd).
bool WICRaster::Data::WicPageKeyLookup(const String& id, Value& out) const
{
	if(IsEqualGUID(cont, GUID_ContainerFormatTiff) && ifd_parsed) {
		int pi = page_index < ifd.ifds.GetCount() ? page_index : 0;
		// TIFF defaults are applied for omitted tags, so consumers do not
		// need to know them: BitsPerSample=1, Photometric=1 (BlackIsZero),
		// SamplesPerPixel=1, Orientation=1 (TIFF6 spec).
		if(id == "BITSPERSAMPLE") {
			const WicIFDTag *t = ifd.Find(pi, 258);
			if(t && t->count >= 1) {
				if(t->count == 1) out = t->value;
				else {
					ValueArray va = WicAsValueArray(t->value);
					if(va.GetCount()) out = va[0];
				}
				return true;
			}
			out = 1;   // TIFF default
			return true;
		}
		else if(id == "SAMPLESPERPIXEL") {
			const WicIFDTag *t = ifd.Find(pi, 277);
			if(t && t->count == 1) { out = t->value; return true; }
			out = 1;   // TIFF default
			return true;
		}
		else if(id == "PHOTOMETRIC") {
			const WicIFDTag *t = ifd.Find(pi, 262);
			if(t && t->count == 1) { out = t->value; return true; }
			out = 1;   // TIFF default (BlackIsZero)
			return true;
		}
		else if(id == "tiff_orientation") {
			const WicIFDTag *t = ifd.Find(pi, 274);
			if(t && t->count == 1) { out = t->value; return true; }
			out = 1;   // TIFF default (top-left)
			return true;
		}
	}
	else if(IsEqualGUID(cont, GUID_ContainerFormatJpeg)) {
		if(id == "orientation") {
			// EXIF orientation, tag 274. WIC keeps EXIF in /app1/ifd;
			// short tags usually surface directly. Miss is normal for
			// JPEGs without EXIF - not an error.
			IWICBitmapDecoder *d = dec;
			if(!d) return false;
			IWICBitmapFrameDecode *frame = NULL;
			if(FAILED(d->GetFrame(page_index, &frame)))
				return false;
			IWICMetadataQueryReader *q = sQueryReader(d, frame, page_index);
			frame->Release();
			if(!q) return false;
			static const wchar_t *paths[] = {
				L"/app1/ifd/{ushort=274}", L"app1/ifd/{ushort=274}",
				L"{ushort=274}", L"/app1/ifd/exif/{ushort=274}",
			};
			for(const wchar_t *path : paths) {
				PROPVARIANT v;
				PropVariantInit(&v);
				if(SUCCEEDED(q->GetMetadataByName(path, &v))) {
					Value val = sPropToValue(v);
					PropVariantClear(&v);
					q->Release();
					if(!val.Is<int>() && !val.Is<double>())
						return false;
					out = val;
					return true;
				}
				PropVariantClear(&v);
			}
			q->Release();
		}
	}
	return false;
}

// Raw tag access by vocabulary id: GetMetaData("tiff:33550"). Task 47e:
// bare-numeric and {ushort=} alias forms are retired (no-alias surface).
bool WICRaster::Data::WicRawTagLookup(const String& id, Value& out) const
{
	if(!ifd_parsed)
		return false;
	int tagnum = -1;
	if(!id.StartsWith("tiff:"))
		return false;   // task 47e: bare-numeric + {ushort=} aliases retired
	tagnum = ScanInt(id.Mid(5));
	if(tagnum <= 0)
		return false;
	int pi = page_index < ifd.ifds.GetCount() ? page_index : 0;
	for(const WicIFDTag& t : ifd.ifds[pi])
		if(t.tag == tagnum) {
			out = t.value;
			return true;
		}
	return false;
}

// JPEG friendly EXIF keys, matching plugin/jpg's names: "orientation",
// "Software", "DateTime", "DateTimeOriginal", "DateTimeDigitized",
// "XResolution", "YResolution", "ResolutionUnit" and the GPS set
// ("GPSLatitude", "GPSLongitude", "GPSAltitude", "GPSImgDirectionRef",
// "GPSImgDirection"). Resolution/GPS values keep plugin/jpg semantics.
// Names resolve onto WIC's native EXIF query paths - both views are
// available at once ("Software" and its native path both work).
bool WICRaster::Data::WicJpegFriendlyLookup(const String& id, Value& out) const
{
	if(!IsEqualGUID(cont, GUID_ContainerFormatJpeg) || !dec)
		return false;

	IWICBitmapFrameDecode *frame = NULL;
	if(FAILED(dec->GetFrame(page_index, &frame)))
		return false;
	IWICMetadataQueryReader *q = sQueryReader(dec, frame, page_index);
	frame->Release();
	if(!q)
		return false;

	// Query one EXIF tag; probes the base IFD and the EXIF sub-IFD.
	// Paths are composed into a plain wchar_t buffer (like a literal) -
	// do NOT round-trip through U++ String/WString here: a temporary
	// lifetime or encoding defect in that path silently broke every
	// composed query, while the hardcoded literal in WicPageKeyLookup
	// worked for the very same tags.
	auto Tag = [&](int tag, Value& val, bool gps_only = false) -> bool {
		// Task 47e: GPS keys probe ONLY the GPS sub-IFD block - tag 2 is
		// GPSLatitude there but NewSubfileType in the base IFD, so the
		// shared-bases probing could silently misroute GPS tags.
		const wchar_t *bases[2];
		int nb = 0;
		if(gps_only)
			bases[nb++] = L"/app1/ifd/gps/{ushort=";
		else {
			bases[nb++] = L"/app1/ifd/{ushort=";
			bases[nb++] = L"/app1/ifd/exif/{ushort=";
		}
		for(int bi = 0; bi < nb; bi++) {
			const wchar_t *base = bases[bi];
			wchar_t path[64];
			lstrcpynW(path, base, 64);
			wchar_t num[16];
			int nt = 0;
			int t = tag;
			do { num[nt++] = L'0' + t % 10; t /= 10; } while(t);
			for(int i = nt - 1; i >= 0; i--) {
				int cl = (int)wcslen(path);
				if(cl >= 63) break;
				path[cl] = num[i];
				path[cl + 1] = 0;
			}
			int cl = (int)wcslen(path);
			if(cl < 63) { path[cl] = L'}'; path[cl + 1] = 0; }
			PROPVARIANT v;
			PropVariantInit(&v);
			if(SUCCEEDED(q->GetMetadataByName(path, &v))) {
				if((v.vt & ~VT_VECTOR) == VT_UI8 && (v.vt & VT_VECTOR)) {
					// Packed rational VECTOR (num low32 | den high32):
					// sPropToValue's vector switch has no VT_UI8 case and
					// nulls these (run-291 proof: tags 6/16/17 singles OK
					// via sPropToValue, tags 2/4 vectors empty). Expand to
					// the {n1,d1,...} flat shape here - the callers' own
					// shape logic (>=6 flattened / ==3 packed) handles it.
					ULONG ne = v.cauh.cElems;
					ValueArray va;
					for(ULONG vi = 0; vi < ne; vi++) {
						int64 p = (int64)v.cauh.pElems[vi].QuadPart;
						va.Add((int)(p & 0xFFFFFFFFLL));
						va.Add((int)(p >> 32));
					}
					val = Value(va);
					PropVariantClear(&v);
					return !val.IsNull();
				}
				val = sPropToValue(v);
				PropVariantClear(&v);
				return !val.IsNull();
			}
			PropVariantClear(&v);
		}
		return false;
	};

	// Reduce one EXIF RATIONAL to a double, accepting both shapes WIC uses:
	// a packed VT_UI8 (numerator in the LOW 32 bits, denominator in the HIGH
	// 32 bits - verified empirically: 300/1 arrived as 0x000000010000012C)
	// or a two-element {num, den} vector. Denominator 0 yields the numerator
	// (plugin/jpg's ExifF5 semantics).
	auto RatVal = [&](const Value& rv, double& out) -> bool {
		if(rv.Is<int64>()) {
			int64 p = rv.Get<int64>();
			int64 num = p & 0xFFFFFFFFLL;
			int64 den = p >> 32;
			out = (double)num / (double)(den ? den : 1);
			return true;
		}
		if(rv.Is<int>()) {
			// Bare integer: a whole rational n = n/1. Run-291/292 lesson:
			// WIC flattens UI4/UI2 rational vectors via sPropToValue into
			// PLAIN ints ([37,1,46,1,22,1]) - the old type gate rejected
			// them and killed every flat shape while the raw vocabulary
			// (no RatVal involved) passed. Boundary conversion: the frozen
			// legacy keys yield doubles (task 47 policy).
			out = (double)rv.Get<int>();
			return true;
		}
		// Unwrap singleton arrays iteratively - a deduced-type lambda
		// cannot reference itself, so recursion is not available here.
		// (rv is NOT int64 here: that case returned above.)
		Value u = rv;
		for(int guard = 0; guard < 8 && u.Is<ValueArray>()
		                   && ValueArray(u).GetCount() == 1; guard++)
			u = WicAsValueArray(u)[0];
		if(u.Is<int64>()) {
			int64 p = u.Get<int64>();
			int64 num = p & 0xFFFFFFFFLL;
			int64 den = p >> 32;
			out = (double)num / (double)(den ? den : 1);
			return true;
		}
		if(u.Is<ValueArray>() && ValueArray(u).GetCount() == 2) {
			ValueArray a = WicAsValueArray(u);
			if(!a[0].Is<double>() && !a[0].Is<int>())
				return false;
			double num = (double)a[0];
			double den = a[1].Is<double>() ? (double)a[1] : (a[1].Is<int>() ? (double)a[1] : 0);
			out = num / (den ? den : 1);
			return true;
		}
		if(u.Is<double>()) {
			out = u.Get<double>();
			return true;
		}
		return false;
	};

	bool hit = false;
	Value v;
	if(id == "orientation") {
		hit = Tag(0x112, v);   // 274
		out = v;
	}
	else if(id == "Software")             hit = Tag(0x131, out);
	else if(id == "DateTime")             hit = Tag(0x132, out);
	else if(id == "DateTimeOriginal")     hit = Tag(0x9003, out);
	else if(id == "DateTimeDigitized")   hit = Tag(0x9004, out);
	else if(id == "ResolutionUnit")       hit = Tag(0x128, out);
	else if(id == "XResolution" || id == "YResolution") {
		// WIC hands back RATIONALs packed (num<<32|den) or as {num,den};
		// plugin/jpg exposes the reduced double.
		Value rv;
		hit = Tag(id[0] == 'X' ? 0x11a : 0x11b, rv);
		double d;
		if(hit)
			hit = RatVal(rv, d), out = d;
	}
	else if(id == "GPSLatitude" || id == "GPSLongitude") {
		Value rv;
		hit = Tag(id == "GPSLatitude" ? 2 : 4, rv, true);
		if(hit) {
			// Three RATIONALs {num,den}: deg + min/60 + sec/3600
			if(rv.Is<ValueArray>() && ValueArray(rv).GetCount() >= 6) {
				ValueArray a = WicAsValueArray(rv);
				double d0, d1, d2;
				auto PN = [](const Value& e, double& o) -> bool {
					if(e.Is<int>())         { o = (double)e.Get<int>(); return true; }
					if(e.Is<int64>())       { o = (double)(int)(e.Get<int64>() & 0xFFFFFFFFLL); return true; }
					if(e.Is<double>())      { o = e.Get<double>(); return true; }
					return false;
				};
				// Six FLAT numbers {n0,d0,n1,d1,n2,d2}: run-293 proof
				// la=37.0294444 = 37 + 1/60 + 46/3600 - the old code read
				// a[0..2] as whole rationals, dropping the {n,d} pairing.
				double n0, n1, n2;
				if(PN(a[0], n0) && PN(a[1], d0) && PN(a[2], n1)
				   && PN(a[3], d1) && PN(a[4], n2) && PN(a[5], d2)) {
					out = n0 / (d0 ? d0 : 1)
					    + n1 / (d1 ? d1 : 1) / 60
					    + n2 / (d2 ? d2 : 1) / 3600;
				}
				else
					hit = false;
			}
			else if(rv.Is<ValueArray>() && ValueArray(rv).GetCount() == 3) {
				// 3 packed rationals (num low32 | den high32) - one entry
				// per component (WIC's multi-RATIONAL shape mirroring its
				// proven single-RATIONAL packed delivery).
				ValueArray a = WicAsValueArray(rv);
				double d0, d1, d2;
				if(RatVal(a[0], d0) && RatVal(a[1], d1) && RatVal(a[2], d2))
					out = d0 + d1 / 60 + d2 / 3600;
				else
					hit = false;
			}
			else if(rv.Is<int64>() || rv.Is<int>() || rv.Is<double>()) {
				// Single value: route through RatVal (packed int64 with
				// num in the LOW 32 bits per the verified 0x00000001-
				// 0000012C layout, whole-number rationals, doubles). The
				// inline copy this replaces had the halves SWAPPED
				// (den/num) - 47e shape-audit find, never exercised by a
				// fixture until the GPS row started failing.
				double d;
				hit = RatVal(rv, d);
				if(hit)
					out = d;
			}
			else
				hit = false;
		}
	}
	else if(id == "GPSAltitude") {
		Value rv;
		double d;
		hit = Tag(6, rv, true) && RatVal(rv, d);
		if(hit)
			out = d;
	}
	else if(id == "GPSImgDirectionRef") {
		Value rv;
		hit = Tag(16, rv, true) && rv.Is<String>();
		if(hit) {
			String s = rv.Get<String>();
			out = s.Mid(0, 1);
		}
	}
	else if(id == "GPSImgDirection") {
		Value rv;
		double d;
		hit = Tag(17, rv, true) && RatVal(rv, d);
		if(hit)
			out = d;
	}

	q->Release();
	return hit;
}

// Task 47e: EXIF/GPS vocabulary synthesis from the WIC query system.
// exif:<HEX tags> (EXIF sub-IFD at /app1/ifd/exif/) and gps:<DECIMAL>
// (GPS sub-IFD at /app1/ifd/gps/) - notation mirrors plugin/jpg's 47c
// surface (each namespace follows its own spec's convention). Enumeration
// surface is reshaped in EnumMetaData (47f). Packed rational VALUES
// (VT_UI8: num in the low 32 bits, den in the high - the empirically
// verified 300/1 = 0x000000010000012C layout) are expanded to the RAW
// flat {num, den, ...} contract. (The default PROPVARIANT branch routes
// other vector forms through sPropToValue + WicAsValueArray; VT_UI8
// singles and vectors are expanded above before it can see them.)
bool WICRaster::Data::WicExifVocabLookup(const String& id, Value& out)
{
	if(!IsEqualGUID(cont, GUID_ContainerFormatJpeg) || !dec)
		return false;
	String lid = ToLower(id);   // case rule: lookup is case-insensitive
	dword tag;
	int    which;   // 0 = exif:, 1 = gps:
	if(lid.StartsWith("exif:") && lid.GetCount() > 5)
		which = 0;
	else if(lid.StartsWith("gps:") && lid.GetCount() > 4)
		which = 1;
	else
		return false;
	String numtxt = lid.Mid(which ? 4 : 5);
	if(numtxt.IsEmpty())
		return false;
	if(which == 0) {
		if(numtxt.GetCount() > 4)
			return false;                // exif: tags are 16-bit
		for(int i = 0; i < numtxt.GetCount(); i++) {
			char c = numtxt[i];
			if(!IsDigit(c) && !(c >= 'a' && c <= 'f')
			                && !(c >= 'A' && c <= 'F'))
				return false;
		}
		tag = 0;   // manual hex accumulate (ScanInt has no String+radix form)
		for(int i = 0; i < numtxt.GetCount(); i++) {
			char c = numtxt[i];
			tag = tag * 16 + (c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
		}
	}
	else {
		for(int i = 0; i < numtxt.GetCount(); i++)
			if(!IsDigit(numtxt[i]))
				return false;
		tag = (dword)ScanInt(numtxt);        // decimal notation
		if(tag > 31)
			return false;                // gps: tags are 0..31 (policy)
	}
	if(!tag && numtxt != "0")
		return false;                    // ScanInt failed or junk

	IWICBitmapFrameDecode *frame = NULL;
	if(FAILED(dec->GetFrame(page_index, &frame)))
		return false;
	IWICMetadataQueryReader *q = sQueryReader(dec, frame, page_index);
	frame->Release();
	if(!q)
		return false;

	// Query path composed into a plain wchar_t buffer (literal-path rule:
	// no U++ String/WString round-trip).
	wchar_t path[64];
	int pl = 0;
	for(LPCWSTR s = (which == 0 ? L"/app1/ifd/exif/{ushort="
	                            : L"/app1/ifd/gps/{ushort=");
	    *s && pl < 63; s++)
		path[pl++] = *s;
	int digits = which == 0
	    ? (tag <= 0xF ? 1 : tag <= 0xFF ? 2 : tag <= 0xFFF ? 3 : 4)
	    : (tag <= 9 ? 1 : tag <= 99 ? 2 : 3);
	wchar_t num[5];
	int nt = 0;
	dword t = tag;
	do { num[nt++] = wchar_t(L'0' + t % 10); t /= 10; } while(t);
	while(nt < digits)
		num[nt++] = L'0';
	for(int i = nt - 1; i >= 0 && pl < 63; i--)
		path[pl++] = num[i];
	if(pl < 63)
		path[pl++] = L'}';
	path[pl] = 0;

	bool hit = false;
	PROPVARIANT v;
	PropVariantInit(&v);
	if(SUCCEEDED(q->GetMetadataByName(path, &v))) {
		switch(v.vt) {
		case VT_I1: case VT_UI1:
		case VT_I2: case VT_UI2:
		case VT_I4: case VT_UI4:
			out = Value((int)(v.vt == VT_I4 ? v.lVal : v.vt == VT_UI4
			                  ? v.ulVal : v.vt == VT_I2 ? v.iVal
			                  : v.vt == VT_UI2 ? v.uiVal
			                  : v.vt == VT_I1 ? v.cVal : v.bVal));
			hit = true;
			break;
		case VT_UI8: {
			// Packed rational -> raw {num, den}.
			int64 p = (int64)v.uhVal.QuadPart;
			ValueArray va;
			va.Add((int)(p & 0xFFFFFFFFLL));
			va.Add((int)(p >> 32));
			out = Value(va);
			hit = true;
			break;
		}
		case VT_VECTOR | VT_UI8: {
			// Packed rational ARRAY -> flat {n1, d1, n2, d2, ...}.
			ULONG n = v.cauh.cElems;
			ValueArray va;
			for(ULONG i = 0; i < n; i++) {
				int64 p = (int64)v.cauh.pElems[i].QuadPart;
				va.Add((int)(p & 0xFFFFFFFFLL));
				va.Add((int)(p >> 32));
			}
			out = Value(va);
			hit = true;
			break;
		}
		case VT_LPSTR:
			out = String(v.pszVal);
			hit = true;
			break;
		case VT_LPWSTR:
			out = WString(v.pwszVal).ToString();
			hit = true;
			break;
		default: {
			// Other vector forms via sPropToValue + WicAsValueArray
			// (VT_VECTOR|VT_UI8 never lands here - case above).
			Value vec = sPropToValue(v);
			ValueArray in = WicAsValueArray(vec);
			if(!in.IsEmpty()) {
				ValueArray va;
				for(int i = 0; i < in.GetCount(); i++)
					va.Add(in[i]);
				out = Value(va);
				hit = true;
			}
			break;
		}
		}
	}
	PropVariantClear(&v);
	q->Release();
	return hit;
}

WICRaster::WICRaster()
{
}

WICRaster::~WICRaster()
{
}

bool WICRaster::Create()
{
	data = new Data;
	return data->Create(GetStream());
}

Size WICRaster::GetSize()
{
	return data ? data->size : Size(0, 0);
}

Raster::Info WICRaster::GetInfo()
{
	Info info;
	if(data) {
		info.kind = data->alpha ? IMAGE_ALPHA : IMAGE_OPAQUE;
		// Source-depth parity with the traditional plugins (their GetInfo
		// reports the depth the FILE stores, not the decode target):
		//   indexed pages -> index bit depth (GIF/palette BMP/PNG/TIFF),
		//   gray TIFF     -> BitsPerSample * SamplesPerPixel via our own
		//                    IFD parser (WIC promotes 1-bps gray to 8-bpp
		//                    gray internally, the IFD keeps the truth),
		//   everything else -> the native WIC pixel format's depth
		//   (24 for 24-bpp BMP/PNG/JPEG baseline, 32 for RGBA PNG, ...).
		if(data->ibpp) {
			info.bpp = data->ibpp;
			info.colors = 1 << data->ibpp;
		}
		else {
			int bpp = 0;
			if(IsEqualGUID(data->cont, GUID_ContainerFormatTiff) && data->ifd_parsed) {
				// BitsPerSample (258, default 1) x SamplesPerPixel (277,
				// default 1) from our own IFD parse: WIC promotes 1-bps
				// gray to 8-bpp gray internally, the IFD keeps the truth.
				int pi = data->page_index < data->ifd.ifds.GetCount() ? data->page_index : 0;
				const WicIFDTag *tb = data->ifd.Find(pi, 258);
				const WicIFDTag *ts = data->ifd.Find(pi, 277);
				int b = 1, s = ts ? (int)ts->value : 1;
				if(tb) {
					if(tb->count == 1)
						b = (int)tb->value;
					else {
						ValueArray bv = WicAsValueArray(tb->value);
						if(bv.GetCount())
							b = (int)bv[0];
					}
				}
				if(b > 0 && s > 0 && b * s <= 64)
					bpp = b * s;
			}
			if(!bpp)
				bpp = sWICNativeBpp(data->fpf);
			info.bpp = bpp ? bpp : 32;
			info.colors = 0;
		}
		// No resolution recorded -> dots 0x0 (task 45: trad convention,
		// user decision); otherwise computed in DecodeFrame from WIC DPI.
		info.dots = data->dots;
		// Orientation: TIFF tag 274 (via our IFD parser, default 1) or JPEG EXIF
		// 274 (via the WIC query reader) - both share the same 1..8 semantics,
		// so both map through plugin/jpg's clamp(v - 1, 0, 7). plugin/tif's
		// FLIP table compensates for its libtiff row-flipping pipeline, which
		// does not apply to WIC's straightforward top-down decode.
		int orient = 0;
		Value v;
		if(data->WicPageKeyLookup("tiff_orientation", v) && IsNumber(v))
			orient = (int)v;
		else if(data->WicPageKeyLookup("orientation", v) && IsNumber(v))
			orient = (int)v;
		if(orient >= 1 && orient <= 8)
			info.orientation = clamp(orient - 1, 0, 7);
	}
	return info;
}

Raster::Line WICRaster::GetLine(int line)
{
	return Line((const RGBA *)(~data->pix + line * data->size.cx), false);
}

int WICRaster::GetPaletteCount()
{
	return data ? data->pal.GetCount() : 0;
}

const RGBA *WICRaster::GetPalette()
{
	return data && data->pal.GetCount() ? &(*data->pal.begin()) : NULL;
}

const RasterFormat *WICRaster::GetFormat()
{
	return data ? &data->fmt : NULL;
}

int WICRaster::GetPageCount()
{
	return data ? data->page_count : 0;
}

int WICRaster::GetActivePage() const
{
	return data ? data->page_index : 0;
}

void WICRaster::SeekPage(int page)
{
	if(data) {
		data->md.Clear();       // per-page metadata: refetch on demand
		data->md_loaded = false;
		data->DecodeFrame(page);
	}
}

int WICRaster::GetPageAspect(int n)
{
	// GIF aspect ratio * 1000, 0 = undefined (reads the logical screen
	// descriptor's raw aspect byte; only GIFs populate 'aspect').
	return data ? data->aspect : 0;
}

int WICRaster::GetPageDelay(int n)
{
	if(!data || n < 0 || n >= data->pages.GetCount())
		return 0;
	return data->pages[n].delay;
}

// plugin/jpg parity: the EXIF-embedded thumbnail (IFD1 0x201/0x202), served
// through WIC's IWICBitmapFrameDecode::GetThumbnail. Empty image = none
// (the common case - not a trace-worthy failure).
Image WICRaster::GetExifThumbnail()
{
	if(!data || !data->dec)
		return Image();
	IWICBitmapFrameDecode *frame = NULL;
	if(FAILED(data->dec->GetFrame(data->page_index, &frame)) || !frame) {
		WICTRACE("thumb_frame", E_FAIL);
		return Image();
	}
	IWICBitmapSource *thumb = NULL;
	HRESULT hr = frame->GetThumbnail(&thumb);
	frame->Release();
	if(FAILED(hr) || !thumb)
		return Image();   // no embedded thumbnail - normal, silent
	UINT w = 0, h = 0;
	Image result;
	WICGuard& wg = WIC();
	if(wg.factory && SUCCEEDED(thumb->GetSize(&w, &h)) && w > 0 && h > 0
	   && (int64)w * h <= 0x40000000) {   // sane cap, same policy as decode
		// Normalize to 32bppBGRA (= U++ RGBA layout on Windows).
		IWICFormatConverter *conv = NULL;
		IWICBitmapSource *src = thumb;
		if(SUCCEEDED(wg->CreateFormatConverter(&conv)) && conv
		   && SUCCEEDED(conv->Initialize(thumb, GUID_WICPixelFormat32bppBGRA,
		                                 WICBitmapDitherTypeNone, NULL, 0.0,
		                                 WICBitmapPaletteTypeCustom)))
			src = conv;
		ImageBuffer ib(Size(w, h));
		if(SUCCEEDED(src->CopyPixels(NULL, w * 4, w * h * 4, (byte *)ib[0]))) {
			// WIC 32bppBGRA -> U++ RGBA: swap the R and B channels.
			for(int y = 0; y < (int)h; y++) {
				RGBA *t = ib[y];
				for(UINT x = 0; x < w; x++) {
					byte b = t[x].b;   // holds the BGRA buffer's R value
					t[x].b = t[x].r;   // r field held B
					t[x].r = b;
					t[x].a = 255;      // EXIF thumbnails are baseline JPEG
				}
			}
			result = ib;
		}
		else
			WICTRACE("thumb_copy", E_FAIL);
		if(conv)
			conv->Release();
	}
	thumb->Release();
	return result;
}

Rect WICRaster::GetPageRect(int n)
{
	if(!data || n < 0 || n >= data->pages.GetCount())
		return Rect(0, 0, 0, 0);
	return data->pages[n].rect;
}

int WICRaster::GetPageDisposal(int n)
{
	if(!data || n < 0 || n >= data->pages.GetCount())
		return 0;
	return data->pages[n].disposal;
}

Value WICRaster::GetMetaData(String id)
{
	if(!data)
		return Value();
	// Enumeration may legitimately yield nothing (WIC enumerates metadata
	// blocks, and a plain TIFF IFD has none) - that is NOT a failure and
	// must not block the direct-query fallback below. Only try loading
	// once per page (md stays empty; QueryMeta works from the readers).
	if(data->md.IsEmpty() && !data->md_loaded) {
		data->md_loaded = true;
		data->LoadFrameMeta(data->page_index);
	}
	// Contract-id exact match (md holds ONLY contract ids since 47f):
	int f = data->md.Find(id);
	if(f >= 0)
		return data->md[f];
	// Task 47f (user decision: FULL RETIREMENT): no native-path lookup
	// forms exist - neither '{ushort=N}' nor '/app1/ifd/...' query-path
	// ids resolve. Metadata access is exactly the enumeration surface:
	// legacy friendly keys plus the three numeric vocabularies.
	// GeoTIFF / TIFF native-tag access: our own IFD parse (independent of
	// WIC's query system, which does not expose these tags). Plugin/tif-
	// compatible friendly keys ("epsg", "GK<n>", "geo_matrix", "nodata")
	// plus raw tag ids ("33550", "tiff:33550", legacy "{ushort=33550}").
	{
		Value v;
		if(data->WicGeoLookup(id, v))
			return v;
		if(data->WicPageKeyLookup(id, v))
			return v;
		if(data->WicJpegFriendlyLookup(id, v))
			return v;
		if(data->WicExifVocabLookup(id, v))
			return v;
		if(data->WicRawTagLookup(id, v))
			return v;
	}
	return Value();
}

void WICRaster::EnumMetaData(Vector<String>& id_list)
{
	id_list.Clear();
	if(!data)
		return;
	if(data->md.IsEmpty() && !data->md_loaded) {
		data->md_loaded = true;
		data->LoadFrameMeta(data->page_index);
	}
	for(int i = 0; i < data->md.GetCount(); i++)
		id_list.Add(data->md.GetKey(i));
	// TIFF: surface the tags our own IFD parser found (WIC enumeration
	// never lists them). Friendly geo keys first, then raw tag numbers.
	if(data->ifd_parsed && data->page_index < data->ifd.ifds.GetCount()) {
		static const char *friendly[] = { "epsg", "geo_matrix", "nodata" };
		for(const char *fk : friendly) {
			Value v;
			if(data->WicGeoLookup(fk, v))
				id_list.Add(fk);
		}
		// Per-page keys (tif parity): listed when the underlying tag exists.
		static const char *pagekeys[] = { "BITSPERSAMPLE", "SAMPLESPERPIXEL",
		                                  "PHOTOMETRIC", "tiff_orientation" };
		for(const char *pk : pagekeys) {
			Value v;
			if(data->WicPageKeyLookup(pk, v))
				id_list.Add(pk);
		}
		const WicIFDTag *gkd = data->ifd.Find(data->page_index, WIC_TIF_GeoKeyDirectory);
		if(gkd && gkd->type == 3 && gkd->count >= 4 && (gkd->count % 4) == 0) {
			ValueArray kv = WicAsValueArray(gkd->value);
			for(int i = 4; i + 3 < kv.GetCount(); i += 4)
				id_list.Add("GK" + AsString((int)kv[i]));
		}
		for(const WicIFDTag& t : data->ifd.ifds[data->page_index])
			id_list.Add("tiff:" + AsString((int)t.tag));
	}
	// JPEG friendly EXIF aliases (native WIC paths are listed by
	// LoadFrameMeta above; these are the plugin/jpg-compatible names).
	if(data && IsEqualGUID(data->cont, GUID_ContainerFormatJpeg)) {
		static const char *jf[] = { "orientation", "Software", "DateTime",
			"DateTimeOriginal", "DateTimeDigitized", "XResolution",
			"YResolution", "ResolutionUnit", "GPSLatitude", "GPSLongitude",
			"GPSAltitude", "GPSImgDirectionRef", "GPSImgDirection" };
		for(const char *fk : jf) {
			Value v;
			if(data->WicJpegFriendlyLookup(fk, v))
				id_list.Add(fk);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WICStreamEncoder
//
// Commits to the stream the moment the LAST scanline arrives (the U++ encoder
// protocol has no finalize hook and SaveFile's stream dies right after Save).

class WICStreamEncoder::Data {
public:
	Size                   sz;
	WICMemStream          *out;
	IWICBitmapEncoder     *enc;
	IWICBitmapFrameEncode *frame;
	bool                   needspal;
	int                    linei;
	Buffer<byte>           buf;
	bool                   ok;
	Stream                *stream;

	void WriteLine(const byte *s);
	bool Commit();

	Data()  { out = NULL; enc = NULL; frame = NULL; needspal = false; linei = 0; ok = false; stream = NULL; direct = true; stride = 0; havepal = false; }
	bool                   direct;   // rows arrive as 4-byte BGRA (vs framework-packed)
	int                    stride;   // packed mode: bytes per row
	bool                   havepal;  // packed mode: framework palette captured
	Vector<dword>          fpal;     // packed mode: palette as WICColor (0xAABBGGRR)
	String                 comment;  // GIF: comment text, copied from the encoder in Start
	~Data()
	{
		Commit();
		if(frame)
			frame->Release();
		if(enc)
			enc->Release();
		if(out)
			out->Release();
	}
};

void WICStreamEncoder::Data::WriteLine(const byte *s)
{
	if(!ok || !buf)
		return;
	// Packed (indexed) rows are 'stride' bytes; BGRA rows are 4*cx.
	int rb = direct ? sz.cx * 4 : stride;
	memcpy(~buf + linei * rb, s, rb);
	linei++;
	if(linei == sz.cy)
		Commit(); // last row: flush while the U++ stream is still alive
}

bool WICStreamEncoder::Data::Commit()
{
	if(!ok)
		return false;
	ok = false; // commit only once

	if(linei != sz.cy) {      // abandoned / incomplete image
		WICTRACE("abandoned", E_ABORT);
		return false;
	}

	WICGuard& w = WIC();
	if(!w.factory) {
		WICTRACE("commit_factory", E_FAIL);
		return false;
	}

	HRESULT      hr = S_OK;
	IWICBitmap  *bitmap = NULL;
	IWICPalette *pal = NULL;
	if(!direct) {
		// Framework-packed rows (indexed TIFF): write the palette, then the
		// rows, directly - no format conversion involved.
		do {
			hr = w->CreatePalette(&pal);
			if(FAILED(hr)) {
				WICTRACE("createpalette", hr);
				break;
			}
			// Vector<> has no '~' (that is Buffer's operator) - use Begin().
			WICColor *palptr = NULL;
			UINT palcnt = 0;
			if(havepal) {
				palptr = (WICColor *)fpal.Begin();
				palcnt = (UINT)fpal.GetCount();
			}
			hr = pal->InitializeCustom(palptr, palcnt);
			if(FAILED(hr)) {
				WICTRACE("palcustom", hr);
				break;
			}
			hr = frame->SetPalette(pal);
			if(FAILED(hr)) {
				WICTRACE("setpalette", hr);
				break;
			}
			hr = frame->WritePixels(sz.cy, stride, stride * sz.cy, ~buf);
			if(FAILED(hr)) {
				WICTRACE("writepixels", hr);
				break;
			}
			hr = frame->Commit();
			if(FAILED(hr)) {
				WICTRACE("framecommit", hr);
				break;
			}
			hr = enc->Commit();
			if(FAILED(hr)) {
				WICTRACE("encodercommit", hr);
				break;
			}
		} while(false);
		if(pal)
			pal->Release();
		if(FAILED(hr))
			return false;
		int64 len = out->Size();
		if(len <= 0) {
			WICTRACE("empty", E_FAIL);
			return false;
		}
		stream->Put64(out->Ptr(), len);
		return true;
	}
	do {
		hr = w->CreateBitmapFromMemory((UINT)sz.cx, (UINT)sz.cy, GUID_WICPixelFormat32bppBGRA,
		                               sz.cx * 4, (UINT)sz.cx * sz.cy * 4, ~buf, &bitmap);
		if(FAILED(hr)) {
			WICTRACE("createbitmap", hr);
			break;
		}

		// GIF encodes 8bppIndexed and needs the palette upfront.
		if(needspal) {
			hr = w->CreatePalette(&pal);
			if(FAILED(hr)) {
				WICTRACE("createpalette", hr);
				break;
			}
			hr = pal->InitializeFromBitmap(bitmap, 256, TRUE);
			if(FAILED(hr)) {
				WICTRACE("palinit", hr);
				break;
			}
			hr = frame->SetPalette(pal);
			if(FAILED(hr)) {
				WICTRACE("setpalette", hr);
				break;
			}
		}

		// WriteSource converts from the buffered BGRA to whatever pixel
		// format was negotiated with the frame.
		WICRect rc;
		rc.X = 0;
		rc.Y = 0;
		rc.Width = sz.cx;
		rc.Height = sz.cy;
		hr = frame->WriteSource(bitmap, &rc);
		if(FAILED(hr)) {
			WICTRACE("writesource", hr);
			break;
		}

		// GIF comment extension (GIFEncoder.Comment parity): write the
		// comment via the metadata query writer BEFORE frame->Commit(),
		// because WIC seals metadata with the frame commit. Path spelling
		// per the GIF metadata block specification ("/commentext/TextEntry").
		// Failure is traced, not fatal - a GIF without its comment is still
		// a valid GIF.
		if(comment.GetCount()) {
			IWICMetadataQueryWriter *qw = NULL;
			hr = frame->GetMetadataQueryWriter(&qw);
			if(SUCCEEDED(hr) && qw) {
				hr = E_FAIL;
				// Verified empirically: "/commentext/TextEntry" + VT_LPSTR is
				// the only spelling WIC's GIF codec accepts (VT_LPWSTR and
				// the {str=} variants get E_INVALIDARG). NOTE: this Windows
				// build accepts the write but does NOT serialize a comment
				// extension into the file - Comment() is therefore
				// best-effort, matching documented codec behavior.
				PROPVARIANT v;
				PropVariantInit(&v);
				size_t nb = comment.GetLength() + 1;
				LPSTR heap = (LPSTR)CoTaskMemAlloc(nb);
				if(heap) {
					memcpy(heap, ~comment, nb);
					v.vt = VT_LPSTR;
					v.pszVal = heap;
					hr = qw->SetMetadataByName(L"/commentext/TextEntry", &v);
					if(FAILED(hr))
						WICTRACE("comment", hr);
					PropVariantClear(&v);   // frees 'heap' legitimately
				}
				qw->Release();
			}
			else
				WICTRACE("querywriter", hr);
		}

		hr = frame->Commit();
		if(FAILED(hr)) {
			WICTRACE("framecommit", hr);
			break;
		}

		hr = enc->Commit();
		if(FAILED(hr)) {
			WICTRACE("encodercommit", hr);
			break;
		}
	}
	while(false);
	if(pal)
		pal->Release();
	if(bitmap)
		bitmap->Release();

	if(FAILED(hr))
		return false;

	// The true output length is the high-water mark tracked by WICMemStream:
	// the BMP encoder (and others that patch headers by seeking back) leaves
	// the stream position inside the file, so position cannot be used here.
	int64 len = out->Size();
	if(len <= 0) {
		WICTRACE("empty", E_FAIL);
		return false;
	}
	WICINFO(String() << "bytes=" << len << "; ");
	stream->Put64(out->Ptr(), len);
	return true;
}

WICStreamEncoder::WICStreamEncoder(const GUID& container_)
{
	container = container_;
	quality = 75;
	bpp = 24;
	gray = false;
}

WICStreamEncoder::~WICStreamEncoder()
{
}

int WICStreamEncoder::GetPaletteCount()
{
	// Indexed TIFF: the framework builds/quantizes the palette for us (see
	// RasterEncoder::SetPalette) and we hand it to the WIC frame in Commit.
	if(IsEqualGUID(container, GUID_ContainerFormatTiff) && bpp >= 1 && bpp <= 8)
		return 1 << bpp;
	// Indexed BMP: same, unless Mono() - BMPEncoder writes a gray ramp
	// instead when grayscale is set (GetPaletteCount() returns 0 there).
	if(IsEqualGUID(container, GUID_ContainerFormatBmp)
	   && (bpp == 1 || bpp == 4 || bpp == 8) && !gray)
		return bpp == 1 ? 2 : bpp == 4 ? 16 : 256;
	// Indexed PNG (PNGEncoder bpp parity): 1/2/4/8 indexed, palette from
	// the framework like the others. Interlace/IMAGE_MASK have no WIC knob
	// (documented deviation - WIC never writes interlaced PNGs).
	if(IsEqualGUID(container, GUID_ContainerFormatPng)
	   && bpp >= 1 && bpp <= 8)
		return 1 << bpp;
	return 0;
}

void WICStreamEncoder::Start(Size sz_)
{
	ASSERT(sz_.cx > 0 && sz_.cy > 0);

	sPendingContainer = String(sWICContainerName(container)) << ": ";

	WICGuard& w = WIC();
	if(!w.factory) {
		WICTRACE("factory", E_FAIL);
		return;
	}

	Data *d = new Data;
	data = d;
	d->sz = sz_;
	d->stream = &GetStream();
	d->comment = comment;   // Data::Commit reads its own copy (GIF comment ext)
	if(sz_.cx <= 0 || sz_.cy <= 0) {
		WICTRACE("size", E_INVALIDARG);
		return;
	}
	int64 pixels = (int64)sz_.cx * sz_.cy;
	if(pixels > INT_MAX / 4) {
		WICTRACE("size", E_INVALIDARG);
		return;
	}
	d->buf.Alloc((int)(pixels * 4));

	// TIFF indexed bpp (TIFEncoder contract) and BMP indexed bpp/16->24
	// (BMPEncoder contract): rows arrive already packed
	// by the framework (RasterFormat::Write below chose 'format' in Start,
	// RasterEncoder::Create allocated line_bytes and WriteLine packs rows),
	// so we disable the BGRA detour entirely for this frame.
	bool bmp_indexed = IsEqualGUID(container, GUID_ContainerFormatBmp)
	                   && (bpp == 1 || bpp == 4 || bpp == 8);
	if(bmp_indexed && gray && bpp != 1)
		bpp = 8;              // Mono(): 8-bpp gray ramp, like BMPEncoder;
	                       // Bpp(1)+Mono() stays 1-bpp with a 2-color ramp
	bool png_indexed = IsEqualGUID(container, GUID_ContainerFormatPng)
	                   && bpp >= 1 && bpp <= 8;   // PNGEncoder bpp parity
	d->direct = !(IsEqualGUID(container, GUID_ContainerFormatTiff)
	               && bpp >= 1 && bpp <= 8)
	          && !bmp_indexed
	          && !png_indexed;
	if(!d->direct) {
		switch(bpp) {
		case 1:  format.Set1mf(); break;
		case 2:  format.Set2mf(); break;
		case 4:  format.Set4mf(); break;
		default: format.Set8();  break;
		}
		// CAUTION: RasterEncoder::GetPalette() returns a valid pointer to
		// UNINITIALIZED data when GetPaletteCount()==0 (e.g. BMP Mono(),
		// which by design provides no framework palette). Gate on the
		// count, never on the pointer.
		int palcount = GetPaletteCount();
		const RGBA *pal = palcount ? GetPalette() : NULL;
		if(pal) {
			d->fpal.SetCount(1 << bpp);
			for(int i = 0; i < (1 << bpp); i++) {
				const RGBA& c = pal[i];
				d->fpal[i] = 0xFF000000u | (c.r << 16) | (c.g << 8) | c.b;
			}
			d->havepal = true;
		}
		// BMP Mono(): no framework palette (GetPaletteCount()==0 above), so
		// synthesize the gray ramp exactly like BmpWrite.cpp does.
		if(IsEqualGUID(container, GUID_ContainerFormatBmp) && gray && !d->havepal) {
			int c = 1 << bpp;
			d->fpal.SetCount(c);
			for(int i = 0; i < c; i++) {
				int g = 255 * i / (c - 1);
				d->fpal[i] = 0xFF000000u | (g << 16) | (g << 8) | g;
			}
			d->havepal = true;
		}
		d->stride = (sz_.cx * bpp + 7) / 8;
	}

	d->out = new WICMemStream();

	// DPI write-back (encoder side of Info::dots): U++ 'dots' holds the
	// physical size in 600-dpi units (see the decoder: dots = px*600/dpi),
	// so dpi = px*600/dots. Applied per frame once created; failure is a
	// trace, not fatal - the codecs may ignore unsupported resolutions.

	HRESULT hr = w->CreateEncoder(container, &GUID_VendorMicrosoftBuiltIn, &d->enc);
	if(FAILED(hr)) {
		WICTRACE("createencoder", hr);
		return;
	}

	// Bind the encoder to the output stream.
	hr = d->enc->Initialize(d->out, WICBitmapEncoderNoCache);
	if(FAILED(hr)) {
		WICTRACE("encinitialize", hr);
		return;
	}

	// Pixel format candidates, in preference order. The BMP encoder has no
	// BGRA support (it would nominally accept it but write a header-only
	// file), so BGR comes first for BMP.
	static const GUID pf_png[] = { GUID_WICPixelFormat32bppBGRA };
	static const GUID pf_jpg[] = { GUID_WICPixelFormat32bppBGRA, GUID_WICPixelFormat24bppBGR };
	static const GUID pf_tif24[] = { GUID_WICPixelFormat32bppBGRA, GUID_WICPixelFormat24bppBGR };
	static const GUID pf_bmp[] = { GUID_WICPixelFormat24bppBGR, GUID_WICPixelFormat32bppBGR };
	static const GUID pf_gif[] = { GUID_WICPixelFormat8bppIndexed };

	const GUID *pf = pf_png;
	int         n = 1;
	if(IsEqualGUID(container, GUID_ContainerFormatJpeg))      { pf = pf_jpg; n = 2; }
	else if(IsEqualGUID(container, GUID_ContainerFormatTiff)) { pf = pf_tif24; n = 2; }
	else if(IsEqualGUID(container, GUID_ContainerFormatBmp))  { pf = pf_bmp; n = 2; }
	else if(IsEqualGUID(container, GUID_ContainerFormatGif))  { pf = pf_gif; n = 1; d->needspal = true; }

	// TIFF bpp (plugin/tif's TIFEncoder contract): 1/2/4/8 indexed, 24/32
	// direct. The framework packs rows via RasterFormat::Write (Start sets
	// 'format'), so the negotiated WIC pixel format must match those bytes.
	GUID tif_pf = GUID_WICPixelFormatDontCare;
	if(IsEqualGUID(container, GUID_ContainerFormatTiff)) {
		switch(bpp) {
		case 1:  tif_pf = GUID_WICPixelFormat1bppIndexed; break;
		case 2:  tif_pf = GUID_WICPixelFormat2bppIndexed; break;
		case 4:  tif_pf = GUID_WICPixelFormat4bppIndexed; break;
		case 8:  tif_pf = GUID_WICPixelFormat8bppIndexed; break;
		default: bpp = 24; /* falls through to candidate list */
		case 24: tif_pf = GUID_WICPixelFormat24bppBGR; break;
		case 32: tif_pf = GUID_WICPixelFormat32bppBGRA; break;
		}
		if(bpp >= 1 && bpp <= 8)
			d->needspal = true;
	}
	else if(bmp_indexed) {
		// BMP packed rows (BMPEncoder 1/4/8 indexed):
		tif_pf = bpp == 8 ? GUID_WICPixelFormat8bppIndexed
		      : bpp == 4 ? GUID_WICPixelFormat4bppIndexed
		      :            GUID_WICPixelFormat1bppIndexed;
		d->needspal = true;
	}
	else if(png_indexed) {
		// PNG packed rows (PNGEncoder 1/2/4/8 indexed):
		tif_pf = bpp == 8 ? GUID_WICPixelFormat8bppIndexed
		      : bpp == 4 ? GUID_WICPixelFormat4bppIndexed
		      : bpp == 2 ? GUID_WICPixelFormat2bppIndexed
		      :            GUID_WICPixelFormat1bppIndexed;
		d->needspal = true;
	}

	// Frame properties must be written into the property bag BEFORE
	// frame->Initialize(). Only JPEG honors ImageQuality.
	IPropertyBag2 *opts = NULL;
	hr = d->enc->CreateNewFrame(&d->frame, &opts);
	if(FAILED(hr)) {
		WICTRACE("createnewframe", hr);
		return;
	}

	if(IsEqualGUID(container, GUID_ContainerFormatJpeg) && opts) {
		wchar_t name[] = L"ImageQuality";
		PROPBAG2 pb[1];
		Zero(pb);
		pb[0].pstrName = name;
		pb[0].vt = VT_R4;
		VARIANT var[1];
		Zero(var);
		var[0].vt = VT_R4;
		var[0].fltVal = (float)(quality / 100.0);
		HRESULT hr2 = opts->Write(1, pb, var);
		if(FAILED(hr2))
			WICTRACE("imagequality", hr2);
		VariantClear(var);
	}

	hr = d->frame->Initialize(opts);
	if(FAILED(hr)) {
		if(opts)
			opts->Release();
		d->frame->Release();
		d->frame = NULL;
		WICTRACE("frameinitialize", hr);
		return;
	}
	if(opts)
		opts->Release();

	hr = d->frame->SetSize(sz_.cx, sz_.cy);
	if(FAILED(hr)) {
		WICTRACE("setsize", hr);
		return;
	}

	// DPI write-back (encoder side of Info::dots): U++ 'dots' holds the
	// physical size in 600-dpi units (decoder: dots = px*600/dpi), so the
	// inverse is dpi = px*600/dots. Only meaningful when dots differs from
	// the pixel size (RasterEncoder::Save copies GetInfo().dots from the
	// source raster; a default-constructed encoder has dots == size == 0).
	// Failure is a trace, not fatal - codecs may ignore unsupported DPIs.
	Size dpi_dots = GetDots();   // public accessor; 'dots' itself is private
	if(dpi_dots.cx > 0 && dpi_dots.cy > 0
	   && (dpi_dots.cx != sz_.cx || dpi_dots.cy != sz_.cy)) {
		double dpi_x = (double)sz_.cx * 600.0 / dpi_dots.cx;
		double dpi_y = (double)sz_.cy * 600.0 / dpi_dots.cy;
		HRESULT hr2 = d->frame->SetResolution(dpi_x, dpi_y);
		if(FAILED(hr2))
			WICTRACE("setresolution", hr2);
	}

	bool fmtok = false;
	HRESULT hr2 = E_FAIL;
	GUID    negotiated = pf[0];
	if(!d->direct) {
		// indexed TIFF: one specific format, no candidates
		negotiated = tif_pf;
		hr2 = d->frame->SetPixelFormat(&negotiated);
		fmtok = SUCCEEDED(hr2);
		if(!fmtok)
			WICTRACE("setpixelformat", hr2);
	}
	else
	for(int i = 0; i < n && !fmtok; i++) {
		GUID fx = pf[i];   // SetPixelFormat writes back the actually chosen format
		hr2 = d->frame->SetPixelFormat(&fx);
		fmtok = SUCCEEDED(hr2);
		if(fmtok)
			negotiated = fx;
		else
			WICTRACE("setpixelformat", hr2);
	}
	if(!fmtok)
		return;

	// SetPixelFormat is in/out (WIC docs): the encoder writes back the
	// CLOSEST pixel format it supports, which may differ from the request.
	// For the packed/indexed path the row layout was fixed at the REQUESTED
	// bpp, so a DIFFERENT DEPTH makes WritePixels fail E_INVALIDARG.
	// Fail here with an explicit diagnostic instead (observed: the WIC
	// TIFF encoder has no 2bppIndexed and substitutes 4bppIndexed).
	// Same-depth substitutions are fine: WIC answers a 1bppIndexed request
	// with an equivalent 1-bit format (BlackWhite), whose packed rows are
	// byte-identical to what the framework produced - that path has always
	// worked, so compare depth, never GUID identity.
	if(!d->direct && sWICNativeBpp(negotiated) != sWICNativeBpp(tif_pf)) {
		sWICDiag() << sPendingContainer << "setpixelformat_substituted="
		           << sWICPFName(negotiated) << "(was " << sWICPFName(tif_pf)
		           << "); ";
		sPendingContainer.Clear();
		return;
	}

	// Record the negotiated format so a bogus container/format combination
	// cannot hide behind silent success.
	WICINFO(String() << "pf=" << sWICPFName(negotiated) << ", ");
	d->ok = true;
	sPendingContainer.Clear();   // no failure: eat the container prefix
}

void WICStreamEncoder::WriteLineRaw(const byte *s)
{
	if(data)
		data->WriteLine(s);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Concrete encoders (GUIDs stay local to this package)

WICPNGEncoder::WICPNGEncoder()                     : WICStreamEncoder(GUID_ContainerFormatPng)  {}
WICPNGEncoder::WICPNGEncoder(int bpp_)            : WICStreamEncoder(GUID_ContainerFormatPng)  { bpp = bpp_; }
WICJPGEncoder::WICJPGEncoder(int q)                : WICStreamEncoder(GUID_ContainerFormatJpeg) { quality = q; }
WICTIFEncoder::WICTIFEncoder(int bpp_)             : WICStreamEncoder(GUID_ContainerFormatTiff) { bpp = bpp_; }
WICBMPEncoder::WICBMPEncoder(int bpp_, bool mono_) : WICStreamEncoder(GUID_ContainerFormatBmp) { bpp = bpp_; gray = mono_; }
WICGIFEncoder::WICGIFEncoder()                     : WICStreamEncoder(GUID_ContainerFormatGif)  {}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Registration

bool IsWICJPG(StreamRaster *s)
{
	Stream& str = s->GetStream();
	int64 pos = str.GetPos();
	int a = str.Get();
	int b = str.Get();
	str.Seek(pos);
	return a == 0xFF && b == 0xD8;
}

INITIALIZER(WICRaster) {
	StreamRaster::Register<WICRaster>();
	SetIsJPGFn(IsWICJPG);
}

}

#endif // PLATFORM_WIN32

