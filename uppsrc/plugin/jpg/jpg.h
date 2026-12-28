#ifndef _plugin_jpg_jpg_h_
#define _plugin_jpg_jpg_h_

#include <Draw/Draw.h>

#if defined(PLATFORM_WIN32) && defined(flagWIC)
// WIC backend: JPEG support served by plugin/wic. JPGRaster is an alias of
// the universal WICRaster, IsJPG maps to IsWICJPG, and JPGEncoder shims the
// plugin/jpg option interface onto WICJPGEncoder (Quality is native).
#include <plugin/wic/wic.h>
#endif

namespace Upp {

#if defined(PLATFORM_WIN32) && defined(flagWIC)

using JPGRaster = WICRaster;
inline bool IsJPG(StreamRaster *s)               { return IsWICJPG(s); }

class JPGEncoder : public WICJPGEncoder {
public:
	JPGEncoder(int quality = 50)                 : WICJPGEncoder(quality) {}
	JPGEncoder& Quality(int q)                   { WICJPGEncoder::Quality(q); return *this; }
};

#else

INITIALIZE(JPGRaster);

class JPGRaster : public StreamRaster {
public:
	class Data;
	One<Data> data;

public:
	JPGRaster();
	~JPGRaster();

	virtual bool    Create();
	virtual Size    GetSize();
	virtual Info    GetInfo();
	virtual Line    GetLine(int line);
	virtual const RGBA *GetPalette();
	virtual const RasterFormat *GetFormat();
	virtual Value   GetMetaData(String id);
	virtual void    EnumMetaData(Vector<String>& id_list);

	Image   GetExifThumbnail();
};

bool IsJPG(StreamRaster *s);

class JPGEncoder : public StreamRasterEncoder {
	class Data;
	One<Data> data;

public:
	JPGEncoder(int quality = 50);
	~JPGEncoder();

	JPGEncoder&  Quality(int q) { quality = q; return *this; }

	virtual int  GetPaletteCount();
	virtual void Start(Size sz);
	virtual void WriteLineRaw(const byte *s);

private:
	int          quality;
};

#endif // WIC

}

#endif
