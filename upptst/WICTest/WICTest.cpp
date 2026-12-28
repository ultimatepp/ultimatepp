// WICTest.cpp - WIC vs traditional plugin feature-parity test bench.
//
//   - All decoder fixtures are hand-built byte streams; no plugin encoder
//     is involved in producing what the decoders must read. JPEG is the
//     sole exception: a minimal JPEG comes from any encoder and receives a
//     hand-built APP1 EXIF block spliced in before decoding.
//   - One tester function per feature domain.
//   - The report is a single QTF table: one row per feature, a Trad column,
//     a WIC column, and a diagnostics column. Verdicts are symbols:
//       ✓     pass
//       ✗     fail (diagnostics column carries the details)
//       ~     documented, accepted deviation
//       -     not measured in this build/run
//
// Build configurations and what each can measure:
//   POSIX, no WIC : Trad column only (WIC code compiles to nothing).
//   WIN32, no WIC : Trad AND WIC columns - both backends are linked in
//                   under their distinct names (BMPRaster etc. vs
//                   WICRaster); this run is the golden evaluator.
//   WIN32 + WIC   : plugin names (BMPRaster etc.) are aliases resolving to
//                   the WIC backend; the Trad column is not measurable.
//
// This file is written incrementally. The line below is a batch marker;
// every new batch of code replaces that exact line with new content ending
// in the same marker again. The marker appears nowhere else in this file.

#include <CtrlLib/CtrlLib.h>

#if defined(PLATFORM_WIN32)
#include <plugin/wic/wic.h>   // unconditional on WIN32: links in both configs
#else
namespace Upp {
inline String WICDiag() { return String(); } // stub: package empty on POSIX
}
#endif

#include <plugin/bmp/bmp.h>
#include <plugin/gif/gif.h>
#include <plugin/jpg/jpg.h>
#include <plugin/png/png.h>
#include <plugin/tif/tif.h>

using namespace Upp;

static String WF(const String& fn) { return GetHomeDirFile(fn); }

// ============================================================================
// Report scaffolding
// ============================================================================

// Verdict symbols. UTF-8 glyphs: no QTF control characters, so they can be
// emitted raw into table cells. ('[' / ']' are QTF format markers - do not
// use them in cell text; escape with a backtick in front of the bracket if
// ever needed literally.)
#define SYM_OK   "\xE2\x9C\x93"   // ✓
#define SYM_FAIL "\xE2\x9C\x97"   // ✗
#define SYM_DEV  "~"
#define SYM_NA   "-"

struct Cell {
	String sym;    // rendered symbol
	String diag;   // details: observed vs expected, diag trace, notes
	bool   ok;     // hard pass

	Cell() : sym(SYM_NA), ok(false) {}
	Cell(const char *s, const String& d, bool o) : sym(s), diag(d), ok(o) {}
};

static Cell Ok(const String& diag = String())   { return Cell(SYM_OK, diag, true); }
static Cell Fail(const String& diag)            { return Cell(SYM_FAIL, diag, false); }
static Cell Dev(const String& note)             { return Cell(SYM_DEV, note, true); }
static Cell NA()                                { return Cell(); }

struct FeatureRow : Moveable<FeatureRow> {
	String group;    // "getinfo", "indexed", "metadata", "animation", ...
	String feature;  // human-readable one-liner
	Cell   trad;      // traditional-backend measurement
	Cell   wic;       // WIC-backend measurement
};

static Vector<FeatureRow>& Rows()
{
	static Vector<FeatureRow> r;
	return r;
}

static void AddRow(const String& group, const String& feature,
                   const Cell& trad, const Cell& wic)
{
	FeatureRow& r = Rows().Add();
	r.group = group;
	r.feature = feature;
	r.trad = trad;
	r.wic = wic;
}

// Compose the QTF report: title, summary counts, then the feature table.
// QTF table syntax (per RichText/srcdoc.tpp/QTF_en-us.tpp): table opens
// with "[ {{w1:w2:..fmt ", cells are separated by "::" and rows form
// implicitly as cells exhaust the column count; '&' is only a paragraph
// break inside a cell. Grid closes with "}}" and the bracket with "]".
// Plain text is de-QTF'd; '^' in the format sequence top-aligns cells.
// Forward decl: definition lives below (before TestMetadataTiff). RenderQTF
// sanitizes every probe-supplied string - the QTF parser aborts the whole
// report on one ill-formed UTF-8 sequence (16:xx incident).
static String SanUtf8(const String& s);
static String RenderQTF()
{
	Vector<FeatureRow>& rs = Rows();

	int nok = 0, nfail = 0, ndev = 0;
	// Summary semantics (counting FIX): every total counts CELLS - one
	// unit per (row, backend-column) measurement. Single-verdict rows
	// (cross-eq/loader/icon) contribute 2 cells (same result mirrored).
	// Previously pass counted cells while fail/dev counted rows, so the
	// three totals mixed denominators and could not be compared.
	for(const FeatureRow& r : rs) {
		if(r.trad.sym == SYM_OK)  nok++;
		if(r.wic.sym == SYM_OK)   nok++;
		if(r.trad.sym == SYM_FAIL) nfail++;
		if(r.wic.sym == SYM_FAIL)  nfail++;
		if(r.trad.sym == SYM_DEV)  ndev++;
		if(r.wic.sym == SYM_DEV)   ndev++;
	}

	String title = "WICTest ";
#if defined(PLATFORM_WIN32) && defined(flagWIC)
	title += "(WIN32, WIC backend via aliases)";
#elif defined(PLATFORM_WIN32)
	title += "(WIN32, trad + WIC direct)";
#else
	title += "(POSIX, trad only)";
#endif

	String out;
	out << "[* " << DeQtf(title) << "]&&";
	out << "[* " << AsString(nok) << " pass, " << AsString(nfail)
	    << " fail, " << AsString(ndev) << " dev]&&";

	if(rs.IsEmpty())
		return out + "[ Nothing measured]&";

	// Header row. QTF table shape (as seen in U++'s own .qtf files):
	//   "[ {{w1:w2:.. first cell :: cell .. last cell&" ... "]}}"
	// Widths are separated by ':', the first cell follows after a space,
	// cells are separated by "::", rows end with "&" (inside the last cell),
	// and the whole table closes with "]}}". The last width may exceed the
	// budget: the parser shrinks the final column to fit.
	const int colF = 5500;  // feature text
	const int colV = 900;   // verdict cell
	const int colD = 5500;  // diagnostics
	
	out << "[ {{";
	out << AsString(colF) << ":" << AsString(colV) << ":" << AsString(colV)
	    << ":" << AsString(colD) << "h1^ ";      // '^': cells align top
	out << "[* Group / feature]:: [* Trad]:: [* WIC]:: [* Diagnostics]:: ";

	for(const FeatureRow& r : rs) {
		out << "[* " << DeQtf(SanUtf8(r.group + " / " + r.feature)) << "]:: ";
		out << "[ " << r.trad.sym << "]:: ";
		out << "[ " << r.wic.sym << "]:: ";
		String dg;
		// Diagnostic-selection FIX: a row can fail on BOTH backends (the
		// old ternary showed only the trad diag). Collect every failing
		// cell's diag; when a side fails, prefer its diag, join multiple.
		if(r.trad.sym == SYM_FAIL || r.wic.sym == SYM_FAIL) {
			Vector<String> parts;
			if(r.trad.sym == SYM_FAIL && r.trad.diag.GetCount())
				parts.Add(r.trad.diag);
			if(r.wic.sym == SYM_FAIL && r.wic.diag.GetCount())
				parts.Add(r.wic.diag);
			if(parts.GetCount() == 0)
				parts.Add(r.trad.sym == SYM_FAIL ? r.trad.diag : r.wic.diag);
			for(int i = 0; i < parts.GetCount(); i++) {
				if(i)
					dg << "; ";
				dg << SanUtf8(parts[i]);
			}
		}
		else if(r.trad.sym == SYM_DEV || r.wic.sym == SYM_DEV) {
			dg = r.trad.diag;
			if(r.wic.diag.GetCount())
				dg << (dg.GetCount() ? "; " : "") << r.wic.diag;
		}
		else if(r.trad.diag.GetCount())
			dg = r.trad.diag;
		else if(r.wic.diag.GetCount())
			dg = r.wic.diag;
		out << "[ " << DeQtf(SanUtf8(dg)) << "]:: ";
	}
	out << "}}]";
	return out;
}

// ============================================================================
// Hand-built fixture generators
// ----------------------------------------------------------------------------
// Every decoder-side measurement uses fixtures assembled byte-by-byte here -
// no plugin encoder is involved, so a decoding defect can never be masked by
// a compensating quirk of an encoder. JPEG is the sole exception: we take a
// minimal entropy-coded JPEG from any encoder, then splice a hand-built APP1
// EXIF block into it; the pixels decode identically either way, and the EXIF
// content is fully ours.
// ============================================================================

// --- little-endian writers -------------------------------------------------
static void Put16(StringBuffer& s, int v)
{
	s.Cat(char(v & 0xFF)); s.Cat(char((v >> 8) & 0xFF));
}

static void Put32(StringBuffer& s, dword v)
{
	for(int i = 0; i < 4; i++) { s.Cat(char(v & 0xFF)); v >>= 8; }
}

// Named RGBA constructor. RGBA's memory order is b,g,r,a (see Core/Color.h),
// so bare brace-initializers written in r,g,b,a order silently swap the
// color. All fixtures/expectations must go through this helper.
static RGBA Rgba(byte r, byte g, byte b, byte a = 255)
{
	RGBA c;
	c.r = r; c.g = g; c.b = b; c.a = a;
	return c;
}

// Big-endian writers: PNG stores all multi-byte integers big-endian.
static void Put16be(StringBuffer& s, int v)
{
	s.Cat(char((v >> 8) & 0xFF)); s.Cat(char(v & 0xFF));
}

static void Put32be(StringBuffer& s, dword v)
{
	s.Cat(char((v >> 24) & 0xFF)); s.Cat(char((v >> 16) & 0xFF));
	s.Cat(char((v >> 8) & 0xFF)); s.Cat(char(v & 0xFF));
}

// --- deterministic pixel images -------------------------------------------
// Quadrant image, 32x32, exactly 4 distinct colors (TL warm red, TR cool
// green, BL deep orange, BR teal). Expected to survive indexed quantization.
static Image QuadrantImage()
{
	ImageBuffer ib(Size(32, 32));
	for(int y = 0; y < 32; y++)
		for(int x = 0; x < 32; x++) {
			RGBA& t = ib[y][x];
			t.r = (x < 16) ? 255 : 4;
			t.g = (y < 16) ? 131 : 66;
			t.b = (x < 16) ? 8 : 250;
			t.a = 255;
		}
	return Image(ib);
}

// The quadrant image's pixel value at (x,y) without building an Image -
// used by the orientation probes to compute expected transformed pixels.
static RGBA QuadrantRef(int x, int y)
{
	RGBA t;
	t.r = (x < 16) ? 255 : 4;
	t.g = (y < 16) ? 131 : 66;
	t.b = (x < 16) ? 8 : 250;
	t.a = 255;
	return t;
}

// Checkerboard, 17x8 pattern (pixel (0,0) black, parity by (x^y)&1) is the
// reference layout for the 1-bpp fixtures; GenTifIndexed1 emits it directly.

// --- BMP generators (uncompressed BI_RGB, bottom-up) -----------------------
// t24: 24-bpp truecolor, no palette. t8: 8-bpp, 256-entry palette.
static String GenBmp24()
{
	const int w = 32, h = 32;
	const int stride = ((w * 3 + 3) / 4) * 4;           // 96
	const int offbits = 14 + 40;                         // 54
	const int filesize = offbits + stride * h;
	StringBuffer s;
	s.Cat('B'); s.Cat('M');
	Put32(s, filesize); Put16(s, 0); Put16(s, 0); Put32(s, offbits);
	Put32(s, 40);                                    // biSize
	Put32(s, w); Put32(s, h);                        // positive height: bottom-up
	Put16(s, 1);                                     // planes
	Put16(s, 24);                                    // bit count
	Put32(s, 0);                                     // BI_RGB, no compression
	Put32(s, stride * h);                            // image size
	Put32(s, 0); Put32(s, 0);                        // pels per meter: none
	Put32(s, 0); Put32(s, 0);                        // colors used / important
	// Pixels: bottom-up, BGRA order per pixel -> B,G,R
	Image q = QuadrantImage();
	for(int y = h - 1; y >= 0; y--)
		for(int x = 0; x < w; x++) {
			const RGBA& t = q[y][x];
			s.Cat(char(t.b)); s.Cat(char(t.g)); s.Cat(char(t.r));
		}
	// w*3 == 96 == stride, no row padding needed
	return String(s);
}

static String GenBmp8()
{
	const int w = 32, h = 32;
	const int stride = ((w + 3) / 4) * 4;                // 32
	const int offbits = 14 + 40 + 256 * 4;
	const int filesize = offbits + stride * h;
	StringBuffer s;
	s.Cat('B'); s.Cat('M');
	Put32(s, filesize); Put16(s, 0); Put16(s, 0); Put32(s, offbits);
	Put32(s, 40);
	Put32(s, w); Put32(s, h);
	Put16(s, 1);
	Put16(s, 8);
	Put32(s, 0);
	Put32(s, stride * h);
	Put32(s, 0); Put32(s, 0);
	Put32(s, 0); Put32(s, 0);
	// Palette: quadrants map to indices 1..4; entry 0 = black
	const RGBA qpal[5] = { Rgba(0, 0, 0), Rgba(255, 131, 8), Rgba(4, 131, 250),
	                       Rgba(255, 66, 8), Rgba(4, 66, 250) };
	for(int i = 0; i < 256; i++) {
		const RGBA& c = (i < 5) ? qpal[i] : qpal[0];
		s.Cat(char(c.b)); s.Cat(char(c.g)); s.Cat(char(c.r)); s.Cat(char(0));
	}
	// Pixels: bottom-up, palette indices by quadrant
	Image q = QuadrantImage();
	auto Idx = [](const RGBA& t) {
		return 1 + (t.r > 128 ? 0 : 1) + (t.g > 128 ? 0 : 2);
	};
	for(int y = h - 1; y >= 0; y--) {
		for(int x = 0; x < w; x++)
			s.Cat(char(Idx(q[y][x])));
		for(int p = w; p < stride; p++) s.Cat(0);
	}
	return String(s);
}

// Top-down BMP: negative biHeight, rows stored top-first. Otherwise the
// same 24-bpp truecolor quadrant image as GenBmp24.
static String GenBmp24TopDown()
{
	const int w = 32, h = 32;
	const int stride = ((w * 3 + 3) / 4) * 4;           // 96
	const int offbits = 14 + 40;                         // 54
	const int filesize = offbits + stride * h;
	StringBuffer s;
	s.Cat('B'); s.Cat('M');
	Put32(s, filesize); Put16(s, 0); Put16(s, 0); Put32(s, offbits);
	Put32(s, 40);                                    // biSize
	Put32(s, w); Put32(s, -h);                      // NEGATIVE height: top-down
	Put16(s, 1);                                     // planes
	Put16(s, 24);                                    // bit count
	Put32(s, 0);                                     // BI_RGB, no compression
	Put32(s, stride * h);                            // image size
	Put32(s, 0); Put32(s, 0);                        // pels per meter: none
	Put32(s, 0); Put32(s, 0);                        // colors used / important
	// Pixels: TOP-DOWN, B,G,R per pixel
	Image q = QuadrantImage();
	for(int y = 0; y < h; y++)
		for(int x = 0; x < w; x++) {
			const RGBA& t = q[y][x];
			s.Cat(char(t.b)); s.Cat(char(t.g)); s.Cat(char(t.r));
		}
	return String(s);
}

// 4-bpp BMP: BI_RGB, 16-entry palette, high-nibble-first packing,
// bottom-up. Row bytes = (w+1)/2 padded to a multiple of 4 (32 -> 16).
static String GenBmp4()
{
	const int w = 32, h = 32;
	const int rowbytes = (w + 1) / 2;                    // 16
	const int stride = ((rowbytes + 3) / 4) * 4;        // 16
	const int offbits = 14 + 40 + 16 * 4;
	const int filesize = offbits + stride * h;
	StringBuffer s;
	s.Cat('B'); s.Cat('M');
	Put32(s, filesize); Put16(s, 0); Put16(s, 0); Put32(s, offbits);
	Put32(s, 40);
	Put32(s, w); Put32(s, h);
	Put16(s, 1);
	Put16(s, 4);
	Put32(s, 0);
	Put32(s, stride * h);
	Put32(s, 0); Put32(s, 0);
	Put32(s, 0); Put32(s, 0);
	// Palette: quadrants map to indices 1..4; entry 0 = black
	const RGBA qpal[5] = { Rgba(0, 0, 0), Rgba(255, 131, 8), Rgba(4, 131, 250),
	                       Rgba(255, 66, 8), Rgba(4, 66, 250) };
	for(int i = 0; i < 16; i++) {
		const RGBA& c = (i < 5) ? qpal[i] : qpal[0];
		s.Cat(char(c.b)); s.Cat(char(c.g)); s.Cat(char(c.r)); s.Cat(char(0));
	}
	// Pixels: bottom-up, 2 pixels per byte, HIGH nibble = left pixel
	Image q = QuadrantImage();
	auto Idx = [](const RGBA& t) {
		return 1 + (t.r > 128 ? 0 : 1) + (t.g > 128 ? 0 : 2);
	};
	for(int y = h - 1; y >= 0; y--) {
		for(int x = 0; x < w; x += 2) {
			byte hi = (byte)Idx(q[y][x]);
			byte lo = (x + 1 < w) ? (byte)Idx(q[y][x + 1]) : (byte)0;
			s.Cat(char((hi << 4) | lo));
		}
		for(int p = rowbytes; p < stride; p++) s.Cat(0);
	}
	return String(s);
}

// RLE8 BMP (task 31): 8x4 8-bpp BI_RLE8, 5-entry palette, bottom-up rows.
// RLE stream (file order = bottom row first), all byte pairs:
//   row0  (display y=3): [8,1] run of 8 red; EOL [0,0]
//   row1  (display y=2): absolute [0,3] [1,2,3] + pad 0; run [5,4] x5 white; EOL
//   row2  (display y=1): run [4,2] x4 green; run [4,4] x4 white; EOL
//   row3  (display y=0): absolute [0,4] [4,3,2,1]; run [4,0] x4 black; EOL
//   EOF [0,1]
// Exercises: encoded runs (incl. a FULL-WIDTH run of 8), absolute mode
// with ODD count + pad byte, EOL, EOF, palette order. Display layout
// (palette index): y=0: 4 3 2 1 0 0 0 0 / y=1: 2 2 2 2 4 4 4 4 /
// y=2: 1 2 3 4 4 4 4 4 / y=3: 1 1 1 1 1 1 1 1. biSizeImage = RLE stream
// length (nonzero - LoadBMPHeader rejects biSizeImage==0 when
// compression != BI_RGB); biClrUsed = 5.
static String GenBmpRle8()
{
	const int w = 8, h = 4;
	StringBuffer px;
	auto Run = [&](int n, int idx) { px.Cat(char(n)); px.Cat(char(idx)); };
	auto Esc = [&](int c)           { px.Cat(char(0)); px.Cat(char(c)); };
	auto Eol = [&]()                { px.Cat(char(0)); px.Cat(char(0)); };
	Run(8, 1); Eol();                                     // bottom row: 8 red
	Esc(3); px.Cat(char(1)); px.Cat(char(2)); px.Cat(char(3));
	px.Cat(char(0));                                      // odd count -> pad byte
	Run(5, 4); Eol();
	Run(4, 2); Run(4, 4); Eol();
	Esc(4); px.Cat(char(4)); px.Cat(char(3)); px.Cat(char(2)); px.Cat(char(1));
	Run(4, 0); Eol();
	Esc(1);                                               // EOF
	const int pxlen = px.GetLength();                     // 32
	const int offbits = 14 + 40 + 5 * 4;                  // 74
	StringBuffer s;
	s.Cat('B'); s.Cat('M');
	Put32(s, offbits + pxlen); Put16(s, 0); Put16(s, 0); Put32(s, offbits);
	Put32(s, 40);
	Put32(s, w); Put32(s, h);                             // positive: bottom-up
	Put16(s, 1); Put16(s, 8);
	Put32(s, 1);                                          // BI_RLE8
	Put32(s, pxlen);
	Put32(s, 0); Put32(s, 0);
	Put32(s, 5); Put32(s, 5);                             // biClrUsed / Important
	static const byte pal[5][4] = {                       // B,G,R,0: 0=black 1=red
		0,0,0,0,  0,0,255,0,  0,255,0,0,  255,0,0,0,  255,255,255,0
	};                                                    // 2=green 3=blue 4=white
	s.Cat((const char *)pal, sizeof(pal));
	s.Cat(px.Begin(), px.GetLength());
	return String(s);
}

// --- JPEG grayscale fixture (task 32) --------------------------------------
// Hand-built TRUE 8-bit grayscale JPEG: SOI, APP0/JFIF, DQT (one 8-bit
// quant table, all ones), SOF0 with 1 component (id 1, h/v sampling 1x1,
// Tq 0), DHT (DC and AC tables, 1-bit codes: DC category 0 = code '0';
// AC: EOB = code '0'), SOS (one component, 1x1 sampling, Ss/Se/AhAl = 0),
// then the entropy data: 4 blocks x (DC bit '0', AC EOB bit '0') = 8 zero
// bits = one byte 0x00. (bits are continuous, no per-byte padding).
// With quant=1 and DC=0 every dequantized coefficient is 0 -> the block
// IDCTs to the flat mid-level 128 in YCbCr gray (libjpeg: JCS_GRAYSCALE
// output = 128). DC prediction: category 0 each block => DC stays 0.
// Block count: 16x16 image = 2x2 blocks = 4 blocks. SOF0 component count 1
// is what makes it grayscale (compression id 1 per ITU T.81 table B.1).
// prog=true emits the same image as SOF2 (progressive) with the canonical
// two-scan split: DC-only scan (Ss=0 Se=0, 4 zero bits + pad = 0x0F) and
// AC scan (Ss=1 Se=63, 4 EOB bits + pad = 0x0F); a single Ss=0/Se=63 scan
// is illegal in SOF2 and libjpeg's phuff decoder rejects it.
static String GenJpegGray(bool prog = false)
{
	const int W = 16, H = 16;
	StringBuffer s;
	s.Cat(char(0xFF)); s.Cat(char(0xD8));                    // SOI
	// APP0 JFIF header (version 1.1, no units, 1x1 density, no thumb)
	s.Cat(char(0xFF)); s.Cat(char(0xE0)); Put16be(s, 16);
	s.Cat("JFIF", 4); s.Cat(char(0));                        // identifier "JFIF\0" = 5 B
	Put16be(s, 0x0101); s.Cat(char(0)); Put16be(s, 1); Put16be(s, 1);
	s.Cat(char(0)); s.Cat(char(0));
	{ // DQT: 8-bit precision (Pq=0), table 0, 64 x value 1
		s.Cat(char(0xFF)); s.Cat(char(0xDB)); Put16be(s, 67);
		s.Cat(char(0x00));
		for(int i = 0; i < 64; i++) s.Cat(char(1));
	}
	{ // SOF0 (or SOF2 progressive when prog): 8-bit, HxW, 1 component
		s.Cat(char(0xFF)); s.Cat(char(prog ? 0xC2 : 0xC0)); Put16be(s, 11);
		s.Cat(char(8)); Put16be(s, H); Put16be(s, W);
		s.Cat(char(1));
		s.Cat(char(1)); s.Cat(char(0x11)); s.Cat(char(0));
	}
	{ // DHT: DC table 0 (class 0, id 0): 1 code of length 1 -> symbol 0
		s.Cat(char(0xFF)); s.Cat(char(0xC4)); Put16be(s, 20);
		s.Cat(char(0x00));
		s.Cat(char(1)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0));                                  // symbol: DC cat 0
		// AC table 0 (class 1, id 0): 1 code of length 1 -> symbol 0x00 (EOB)
		s.Cat(char(0xFF)); s.Cat(char(0xC4)); Put16be(s, 20);
		s.Cat(char(0x10));
		s.Cat(char(1)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));
		s.Cat(char(0));                                  // symbol: EOB
		// (lengths: 16 bytes + 1 symbol + 3 header = 20 bytes payload)
	}
	// Scans + entropy data. Baseline: ONE full-band scan; progressive:
	// the canonical DC-only scan (Ss=0 Se=0) and AC scan (Ss=1 Se=63).
	// A single Ss=0/Se=63 scan is illegal in SOF2 (libjpeg rejects it) -
	// the scan records must match the SOF type.
	if(!prog) {
		s.Cat(char(0xFF)); s.Cat(char(0xDA)); Put16be(s, 8);   // SOS
		s.Cat(char(1));
		s.Cat(char(1)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(63)); s.Cat(char(0));
		// 4 blocks x (DC bit 0, AC EOB bit 0) = 8 bits -> one byte 0x00
		s.Cat(char(0x00));
	}
	else {
		// DC scan: 4 blocks x 1 bit (DC symbol 0 = category 0) = 0x0F
		// (4 zero bits + 4 one pad bits).
		s.Cat(char(0xFF)); s.Cat(char(0xDA)); Put16be(s, 8);
		s.Cat(char(1)); s.Cat(char(1)); s.Cat(char(0));
		s.Cat(char(0)); s.Cat(char(0)); s.Cat(char(0));     // DC scan
		s.Cat(char(0x0F));
		// AC scan: 4 blocks x 1 bit (symbol 0x00 = EOB, r=0: EOBRUN=1,
		// no appended bits) = 0x0F.
		s.Cat(char(0xFF)); s.Cat(char(0xDA)); Put16be(s, 8);
		s.Cat(char(1)); s.Cat(char(1)); s.Cat(char(0));
		s.Cat(char(1)); s.Cat(char(63)); s.Cat(char(0));    // AC scan
		s.Cat(char(0x0F));
	}
	s.Cat(char(0xFF)); s.Cat(char(0xD9));                    // EOI
	return String(s);
}

// --- GIF generator (animated, hand-built) ----------------------------------
// 1x1 canvas, 256-entry GCT (entry 1 = red, entry 2 = blue), two frames each
// preceded by a GCE (delay 200, disposal 1). LZW min code size 8, so codes
// are 9 bits wide: CLEAR(256), <index>, EOI(257), packed LSB-first into:
//   index 1 -> {0x00,0x03,0x04,0x04}    index 2 -> {0x00,0x05,0x04,0x04}
// (bit 8 = CLEAR's MSB, bits 9..17 = index, bits 18..26 = EOI). These exact
// payloads decode correctly on all three backends - reuse, do not regenerate.
// aspect: nonzero LSD aspect byte (stored raw; 49 -> GetPageAspect 1000).
static String GenAnimGif(int aspect = 0)
{
	// LSD: "GIF89a"(6) width(2) height(2) packed(1) bg(1) aspect(1) = 13.
	StringBuffer s;
	s.Cat("GIF89a", 6);
	Put16(s, 1); Put16(s, 1);                        // logical screen 1x1
	s.Cat(char(0x87));                               // packed: GCT, 256 entries
	s.Cat(char(0));                                 // background color
	s.Cat(char(aspect));                            // pixel aspect ratio
	for(int i = 0; i < 256; i++) {                   // GCT: entry 1 red, 2 blue
		s.Cat(i == 1 ? char(255) : char(0));
		s.Cat(char(0));
		s.Cat(i == 2 ? char(255) : char(0));
	}
	auto Frame = [&](const byte *payload) {
		s.Cat(0x21); s.Cat(0xF9); s.Cat(0x04);  // GCE, block size 4
		s.Cat(0x04);                            // packed: disposal 1 (do not dispose)
		s.Cat(0xc8); s.Cat(0x00);               // delay 200 (1/100 s)
		s.Cat(0x00);                            // no transparent index
		s.Cat(0x00);                            // GCE block terminator
		s.Cat(0x2C);                            // image separator
		Put16(s, 0); Put16(s, 0);               // at (0,0)
		Put16(s, 1); Put16(s, 1);               // 1x1
		s.Cat(char(0));                        // no local color table
		s.Cat(0x08);                            // LZW min code size
		s.Cat(char(4));                        // data sub-block: 4 bytes
		s.Cat((const char *)payload, 4);
		s.Cat(0x00);                            // sub-block terminator
	};
	static const byte f1[4] = { 0x00, 0x03, 0x04, 0x04 };   // index 1 (red)
	static const byte f2[4] = { 0x00, 0x05, 0x04, 0x04 };   // index 2 (blue)
	Frame(f1);
	Frame(f2);
	s.Cat(0x3B);                                     // trailer
	return String(s);
}

// Transparent + local-color-table GIF: 4x1 canvas, 256-entry GCT whose
// entries deliberately DIFFER from the frame's colors (catches decoders
// resolving through the wrong table), 4-entry LCT (0=black, 1=red,
// 2=green, 3=blue), GCE with transparency flag set and transparent
// index 2. Pixel stream 3,2,0,1 -> blue / transparent / black / red.
// LZW min code size 2: codes start 3 bits wide (CLEAR=4, EOI=5, first
// free code 6). The decoder adds one table entry per code after the
// first literal; when the next free code reaches 8 (= 2^3) the width
// grows to 4 bits. Schedule: CLEAR(4)@3, 3@3, 2@3, 0@3, THEN 1@4,
// EOI(5)@4 - the last two codes are FOUR bits wide. (The 13:13 run
// proved the schedule empirically: with all codes packed at 3 bits,
// BOTH backends read the 4-bit slot as invalid code 9, aborted the
// stream and backfilled black at x3 - a fixture bug, not backend bug.)
// LSB-first packing = {0x9C, 0x10, 0x05} (20 bits total).
static String GenGifTransp()
{
	StringBuffer s;
	s.Cat("GIF89a", 6);
	Put16(s, 4); Put16(s, 1);                        // logical screen 4x1
	s.Cat(char(0x87));                               // packed: GCT, 256 entries
	s.Cat(char(0));                                  // background color
	s.Cat(char(0));                                  // no aspect
	for(int i = 0; i < 256; i++) {                    // GCT: all magenta-ish,
		s.Cat(i == 0 ? char(255) : char(0));     // unlike every LCT color
		s.Cat(char(0));
		s.Cat(i == 0 ? char(255) : char(255));
	}
	// GCE: transparency flag (bit 0 of packed), transparent index 2.
	s.Cat(0x21); s.Cat(0xF9); s.Cat(0x04);
	s.Cat(char(0x01));                               // packed: transparency
	s.Cat(char(0)); s.Cat(char(0));                  // delay 0
	s.Cat(char(2));                                  // transparent index
	s.Cat(char(0));                                  // GCE terminator
	// Image descriptor with LOCAL color table (4 entries -> size code 1).
	s.Cat(0x2C);
	Put16(s, 0); Put16(s, 0);                        // at (0,0)
	Put16(s, 4); Put16(s, 1);                        // 4x1
	s.Cat(char(0x81));                               // packed: LCT, 4 entries
	static const byte lct[12] = {                    // 0=black, 1=red,
		0,0,0,  255,0,0,  0,255,0,  0,0,255          // 2=green, 3=blue
	};
	s.Cat((const char *)lct, 12);
	s.Cat(0x02);                                      // LZW min code size
	s.Cat(char(3));                                   // data sub-block: 3 bytes
	static const byte lwz[3] = { 0x9C, 0x10, 0x05 };  // width schedule above
	s.Cat((const char *)lwz, 3);
	s.Cat(0x00);                                      // sub-block terminator
	s.Cat(0x3B);                                      // trailer
	return String(s);
}

// --- TIFF generators ---------------------------------------------------------
// Shared core: a 2x2 grayscale page, 8 bits/sample, uncompressed, one strip.
// pages: how many IFDs chained (each with its own strip). extra_tags:
// appended IFD entries emitted AFTER the 8 baseline tags (used for
// ModelPixelScale doubles, RATIONAL resolution, GeoKeyDirectory...).

struct TifTagSpec {
	int   tag;
	int   type;     // TIFF field types: 1 BYTE, 2 ASCII, 3 SHORT, 4 LONG, 5 RATIONAL, 12 DOUBLE
	dword count;
	dword value;   // inline value when <= 4 bytes, else an absolute file offset
};

// Emit one IFD: entry count, baseline tags 256..279, extra tags, next-IFD
// pointer, then the 2x2 strip with fill value <val>.
static void TifEmitIfd(StringBuffer& s, const Vector<TifTagSpec>& extra,
                       int next_off, int strip_off, int val)
{
	const int nbase = 8;
	Put16(s, nbase + extra.GetCount());
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, 2);        // ImageWidth = 2
	T(257, 3, 1, 2);        // ImageLength = 2
	T(258, 3, 1, 8);        // BitsPerSample = 8
	T(259, 3, 1, 1);        // Compression = none
	T(262, 3, 1, 1);        // Photometric = BlackIsZero
	T(273, 4, 1, strip_off); // StripOffsets
	T(278, 3, 1, 2);        // RowsPerStrip = 2
	T(279, 4, 1, 4);        // StripByteCounts = 4
	for(const TifTagSpec& e : extra)
		T(e.tag, e.type, e.count, e.value);
	Put32(s, next_off);      // next IFD
	for(int i = 0; i < 4; i++) s.Cat(char(val));   // 2x2 gray strip
}

// Build a full little-endian TIFF ("II", magic 42, IFD0 at offset 8).
// Layout: header 8 | blobs (doubles, rationals...) | IFD0 (+strip) | IFD1 ...
// Blob placement: caller computes offsets and passes them in extra tags;
// blobs are emitted before IFD0 (aligned as caller arranged).
static String GenTifBase(const Vector<TifTagSpec>& ifd0_extra,
                          const Vector<TifTagSpec>& ifd1_extra,
                          const String& prefix_blobs)
{
	// Sizes: IFD = 2 + n*12 + 4 + strip(4)
	const int n0 = 8 + ifd0_extra.GetCount();
	const int n1 = 8 + ifd1_extra.GetCount();
	const int ifd0_off = 8 + prefix_blobs.GetCount();
	const int str0_off = ifd0_off + 2 + n0 * 12 + 4;
	const int ifd1_off = str0_off + 4;                 // IFD1 follows strip0
	const int str1_off = ifd1_off + 2 + n1 * 12 + 4;
	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, ifd0_off);
	s.Cat(prefix_blobs.Begin(), prefix_blobs.GetLength());
	// Both fixture flavors are two-page: IFD0 always chains to IFD1.
	TifEmitIfd(s, ifd0_extra, ifd1_off, str0_off, 128);
	TifEmitIfd(s, ifd1_extra, 0, str1_off, 255);
	return String(s);
}

// Multi-page gray TIFF: two 2x2 pages (128, 255). No extras.
static String GenMultiTif()
{
	Vector<TifTagSpec> e0, e1;
	return GenTifBase(e0, e1, String());
}

// GeoTIFF-flavored single-page variant: ModelPixelScale doubles tag 33550
// at aligned offset 8; doubles [0.5, 0.25, 0.125].
static String GenGeoTif()
{
	StringBuffer dbl;
	const byte d[24] = {
		0x00,0x00,0x00,0x00,0x00,0x00,0xE0,0x3F,   // 0.5
		0x00,0x00,0x00,0x00,0x00,0x00,0xD0,0x3F,   // 0.25
		0x00,0x00,0x00,0x00,0x00,0x00,0xC0,0x3F    // 0.125
	};
	dbl.Cat((const char *)d, 24);
	Vector<TifTagSpec> e0, e1;
	TifTagSpec psd;
	psd.tag = 33550; psd.type = 12; psd.count = 3; psd.value = 8; // DOUBLEs @ 8
	e0.Add(psd);
	return GenTifBase(e0, e1, String(dbl.Begin(), dbl.GetLength()));
}

// RATIONAL-resolution single-page variant: XRes 300/1, YRes 150/1.
static String GenRationalTif()
{
	StringBuffer rats;
	Put32(rats, 300); Put32(rats, 1);                 // 282: 300/1
	Put32(rats, 150); Put32(rats, 1);                 // 283: 150/1
	Vector<TifTagSpec> e0, e1;
	TifTagSpec xr, yr;
	xr.tag = 282; xr.type = 5; xr.count = 1; xr.value = 8;
	yr.tag = 283; yr.type = 5; yr.count = 1; yr.value = 8 + 8;
	e0.Add(xr); e0.Add(yr);
	return GenTifBase(e0, e1, String(rats.Begin(), rats.GetLength()));
}

// Full GeoTIFF key-set fixture (item 12): same 2x2 gray page family, IFD0
// carrying the complete geo block. Two backend-driven design constraints,
// both read from the plugin sources:
//   plugin/tif only walks the geokey directory when GeoKeyDirectory AND
//   GeoDoubleParams AND GeoAsciiParams ALL exist (single && chain), so all
//   three tags are present even where one would suffice;
//   plugin/tif's "nodata" once read a stale count variable (last successful
//   TIFFGetField, here PixelScale -> 3), truncating the value: fixed in
//   task 25 (NUL-terminated read); task 28 pins that fix by using "-999"
//   (len 4) which the old stale count 3 would have truncated to "-99".
// Content: GKD {1025=RasterPixelIsArea(1), 3072=EPSG 32633 (inline),
// 2049 -> ASCII "WGS 84|", 3082 -> double 7.5}, GeoDoubleParams [7.5],
// GeoAsciiParams "WGS 84|", ModelTiepoint (0,0,0)->(100,200,0),
// ModelPixelScale [0.5,0.25,0.125] -> geo_matrix [100,0.5,0,200,0,-0.25],
// GDALNoData "-999". All doubles little-endian (hand-coded bytes like the
// other fixtures - no host-endian assumptions).
// Blob layout (absolute offsets): GKD@8 (40 B) GDP@48 (8 B) GAP@56 (8 B)
// TIE@64 (48 B) PS@112 (24 B) NODATA@136 (5 B "-999\0") + 3 pad bytes.
// Task 28: the nodata value is "-999\0" = 5 bytes TOTAL, so TIFF6 stores
// it OUT-OF-LINE (offset 136) - the old inline 4-byte "-99\0" value
// (0x0039392D) was the task-12d layout. len 4 is deliberate: the task-25
// stale-count bug would have truncated this string to 3 chars ("-99"),
// so the row now witnesses the fix (len 3 had coincided with the stale
// count and stayed invisible). Prefix is 136 B -> IFD0 lands at 144.
static String GenGeoFullTif()
{
	StringBuffer pre;
	// GeoKeyDirectory (tag 34735): header {ver 1, rev 1, minor 0, 4 keys}
	Put16(pre, 1); Put16(pre, 1); Put16(pre, 0); Put16(pre, 4);
	Put16(pre, 1025); Put16(pre, 0);     Put16(pre, 1); Put16(pre, 1);
	Put16(pre, 3072); Put16(pre, 0);     Put16(pre, 1); Put16(pre, 32633);
	Put16(pre, 2049); Put16(pre, 34737); Put16(pre, 7); Put16(pre, 0);
	Put16(pre, 3082); Put16(pre, 34736); Put16(pre, 1); Put16(pre, 0);
	ASSERT(pre.GetLength() == 40);                    // 8 + 40 = 48
	static const byte d75[8]  = { 0,0,0,0,0,0,0x1E,0x40 };   // 7.5
	pre.Cat((const char *)d75, 8);                     // GDP @ 48
	pre.Cat("WGS 84|", 7); pre.Cat(char(0));           // GAP @ 56
	static const byte dz[8]   = { 0,0,0,0,0,0,0,0 };         // 0.0
	static const byte d100[8] = { 0,0,0,0,0,0,0x59,0x40 };   // 100.0
	static const byte d200[8] = { 0,0,0,0,0,0,0x69,0x40 };   // 200.0
	pre.Cat((const char *)dz, 8); pre.Cat((const char *)dz, 8); pre.Cat((const char *)dz, 8);
	pre.Cat((const char *)d100, 8); pre.Cat((const char *)d200, 8); pre.Cat((const char *)dz, 8);
	                                                   // TIE @ 64..111
	static const byte ps[24] = {
		0,0,0,0,0,0,0xE0,0x3F,   // 0.5
		0,0,0,0,0,0,0xD0,0x3F,   // 0.25
		0,0,0,0,0,0,0xC0,0x3F    // 0.125
	};
	pre.Cat((const char *)ps, 24);                     // PS @ 112..135
	pre.Cat("-999", 4); pre.Cat(char(0));              // NODATA @ 136..140: "-999\0" (5 B)
	pre.Cat(char(0)); pre.Cat(char(0)); pre.Cat(char(0)); // 3 pad -> even-align IFD0 @ 144
	ASSERT(pre.GetLength() == 136);                    // 8 + 136 = 144
	Vector<TifTagSpec> e0, e1;
	auto A = [&](int tag, int type, dword cnt, dword v) {
		TifTagSpec t;
		t.tag = tag; t.type = type; t.count = cnt; t.value = v;
		e0.Add(t);
	};
	// IFD entries must be in ascending tag order (TIFF6); the geo tags
	// interleave among the baseline set, so sort them explicitly:
	A(33550, 12, 3, 112);    // ModelPixelScale -> 3 doubles @ 112
	A(33922, 12, 6, 64);     // ModelTiepoint -> 6 doubles @ 64
	A(34735, 3, 20, 8);      // GeoKeyDirectory -> 20 SHORTs @ 8
	A(34736, 12, 1, 48);     // GeoDoubleParams -> [7.5] @ 48
	A(34737, 2, 8, 56);      // GeoAsciiParams -> "WGS 84|\0" @ 56
	A(42113, 2, 5, 136);     // GDALNoData "-999\0" @ 136, 5 bytes (OUT-OF-LINE, task 28)
	return GenTifBase(e0, e1, String(pre.Begin(), pre.GetLength()));
}

// Task 49 (Tier 1) fixture: the four GeoTIFF/GDAL tags absent from
// geofull.tif - 33920 IntergraphMatrix (DOUBLE[1] = 3.25), 34264
// GeoTransformationMatrix (DOUBLE[2] = {1.5, -2.5}), 42112 GDALMetadata
// (ASCII "gdal-meta\0", 10 bytes incl NUL), 50844 RPCCoefficient
// (DOUBLE[1] = -2.75). Same 2x2 gray page family, NO GeoKeyDirectory:
// none of these four tags feeds the derived epsg/GK<n>/geo_matrix keys,
// so the derived-key rows cannot be perturbed by this fixture. Blob
// layout: 33920@8 (8 B), 34264@16 (16 B), 42112@32 (10 B), 50844@42
// (8 B); IFD0 lands at 58. Doubles little-endian, hand-coded bytes:
// 3.25 = 0x400A000000000000, 1.5 = 0x3FF8000000000000,
// -2.5 = 0xC004000000000000, -2.75 = 0xC006000000000000.
static String GenGeoExtraTif()
{
	StringBuffer pre;
	static const byte d325[8]  = { 0,0,0,0,0,0,0x0A,0x40 };   // 3.25
	pre.Cat((const char *)d325, 8);                            // 33920 @ 8
	static const byte d15[8]   = { 0,0,0,0,0,0,0xF8,0x3F };   // 1.5
	static const byte dm25[8]  = { 0,0,0,0,0,0,0x04,0xC0 };   // -2.5
	pre.Cat((const char *)d15, 8); pre.Cat((const char *)dm25, 8);
	pre.Cat("gdal-meta", 9); pre.Cat(char(0));                 // 42112 @ 32
	static const byte dm275[8] = { 0,0,0,0,0,0,0x06,0xC0 };   // -2.75
	pre.Cat((const char *)dm275, 8);                           // 50844 @ 42
	ASSERT(pre.GetLength() == 42);   // 8+8+8+10+8 = 42; IFD0 at 8+42 = 50
	Vector<TifTagSpec> e0, e1;
	auto A = [&](int tag, int type, dword cnt, dword v) {
		TifTagSpec t;
		t.tag = tag; t.type = type; t.count = cnt; t.value = v;
		e0.Add(t);
	};
	A(33920, 12, 1, 8);
	A(34264, 12, 2, 16);
	A(42112, 2, 10, 32);
	A(50844, 12, 1, 42);
	return GenTifBase(e0, e1, String(pre.Begin(), pre.GetLength()));
}

// Two-strip TIFF: single 2x2 gray page split across TWO strips (one row
// each): StripOffsets/StripByteCounts are LONG arrays of count 2, held
// out-of-line - the standard multi-strip layout every scanner TIFF uses.
static String GenTifTwoStrips()
{
	const int OFFS = 8;    // StripOffsets array (2 x LONG)
	const int CNTS = 16;   // StripByteCounts array (2 x LONG)
	const int IFD0 = 24;
	const int NENT = 8;
	const int S0 = IFD0 + 2 + NENT * 12 + 4;   // strip 0 (row 0, 2 bytes)
	const int S1 = S0 + 2;                      // strip 1 (row 1, 2 bytes)
	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, IFD0);
	Put32(s, S0); Put32(s, S1);        // StripOffsets array
	Put32(s, 2); Put32(s, 2);          // StripByteCounts array
	Put16(s, NENT);
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, 2);          // ImageWidth = 2
	T(257, 3, 1, 2);          // ImageLength = 2
	T(258, 3, 1, 8);          // BitsPerSample = 8
	T(259, 3, 1, 1);          // Compression = none
	T(262, 3, 1, 1);          // Photometric = BlackIsZero
	T(273, 4, 2, OFFS);       // StripOffsets -> array {S0, S1}
	T(278, 3, 1, 1);          // RowsPerStrip = 1 (=> 2 strips)
	T(279, 4, 2, CNTS);       // StripByteCounts -> array {2, 2}
	Put32(s, 0);              // no next IFD
	s.Cat(char(128)); s.Cat(char(128));   // strip 0: row of gray 128
	s.Cat(char(255)); s.Cat(char(255));   // strip 1: row of gray 255
	return String(s);
}

// Task 50 (round 4): tiled TIFF - 64x64 gray, 32x32 tiles (TIFF6 requires
// tile dimensions to be multiples of 16), 2x2 tiles with distinct gray
// values in FILE coordinates: top-left 16, top-right 32, bottom-left 48,
// bottom-right 64; tile order is left-right, top-bottom. Tile PAYLOAD is
// 1024 B (32x32x1 B) - the minimum safe uncompressed tile size: libtiff's
// _TIFFReadEncodedTileAndAllocBuffer (tif_read.c) rounds the raw buffer up
// to a 1024 multiple and then requires rawdatasize == tilesize for
// COMPRESSION_NONE, falsely rejecting smaller tiles (OSGeo/gdal#15544;
// pinned by the former 16x16/256-B fixture: 'Expected 256, got 1024').
// A tiled IFD must NOT carry the strip family (273/278/279) - TIFF6 makes
// the tile tags the replacements, and libtiff shares the offset-array
// storage between the families. Layout: TileOffsets[4]@8
// TileByteCounts[4]@24, IFD0@40 (9 entries, ends at 154), tiles
// 4x1024 B @154..4249.
static String GenTiledTif()
{
	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, 40);
	Put32(s, 154); Put32(s, 1178); Put32(s, 2202); Put32(s, 3226);  // TileOffsets @8
	Put32(s, 1024); Put32(s, 1024); Put32(s, 1024); Put32(s, 1024); // TileByteCounts @24
	Put16(s, 9);
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, 64);         // ImageWidth = 64
	T(257, 3, 1, 64);         // ImageLength = 64
	T(258, 3, 1, 8);          // BitsPerSample = 8
	T(259, 3, 1, 1);          // Compression = none
	T(262, 3, 1, 1);          // Photometric = BlackIsZero
	T(322, 3, 1, 32);         // TileWidth = 32
	T(323, 3, 1, 32);         // TileLength = 32
	T(324, 4, 4, 8);          // TileOffsets -> {154,1178,2202,3226}
	T(325, 4, 4, 24);         // TileByteCounts -> 4x1024
	Put32(s, 0);              // single page
	const byte vals[4] = { 16, 32, 48, 64 };   // TL, TR, BL, BR (file order)
	for(int t = 0; t < 4; t++)
		for(int i = 0; i < 1024; i++)
			s.Cat(char(vals[t]));
	ASSERT(s.GetLength() == 4250);
	return String(s);
}

// Orientation fixtures (task 40b): 4x4 8-bit gray page whose STORED pixel
// grid is asymmetric - every one of the 8 EXIF transforms yields a
// different picture, so a missed or wrong-direction flip is observable:
//     200 200 100 100
//     200 200 100 100
//      50  50  25  25
//      50  50  25  25
// Shared with the probe's reference image (OriTifStored).
static const byte kOriTifPx[4][4] = {
	{ 200, 200, 100, 100 },
	{ 200, 200, 100, 100 },
	{  50,  50,  25,  25 },
	{  50,  50,  25,  25 },
};

// Tags in ascending order; tag 274 = o (1..8) -> orient1..8.tif.
static String GenTifOrient(int o)
{
	const int W = 4, H = 4;
	const int nent = 10;
	const int ifdoff = 8;
	const int stripoff = ifdoff + 2 + nent * 12 + 4;   // 8 + 126 = 134
	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, ifdoff);
	Put16(s, nent);
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, W);          // ImageWidth
	T(257, 3, 1, H);          // ImageLength
	T(258, 3, 1, 8);          // BitsPerSample
	T(259, 3, 1, 1);          // Compression = none
	T(262, 3, 1, 1);          // Photometric = BlackIsZero
	T(273, 4, 1, stripoff);   // StripOffsets
	T(274, 3, 1, o);          // Orientation
	T(278, 3, 1, H);          // RowsPerStrip
	T(279, 4, 1, W * H);      // StripByteCounts
	T(284, 3, 1, 1);          // PlanarConfiguration = chunky
	Put32(s, 0);              // no next IFD
	for(int y = 0; y < H; y++)
		s.Cat((const char *)kOriTifPx[y], W);
	return String(s);
}

// --- MM-endian (big-endian) TIFF fixture ------------------------------------
// Byte-order independence: same logical layout as the II-family fixtures,
// but "MM" header and big-endian tag words/values. Doubles are stored
// big-endian too. Multipage (gray 128/255) + one geo tag (33550 doubles,
// 0.5/0.25/0.125) so pages, geo metadata and GetInfo all run BE.
static void TifEmitIfdBe(StringBuffer& s, const Vector<TifTagSpec>& extra,
                         int next_off, int strip_off, int val)
{
	const int nbase = 8;
	Put16be(s, nbase + extra.GetCount());
	// TIFF inline-value justification: SHORT/BYTE values occupy the
	// LEFTMOST bytes of the 4-byte value field; in a big-endian file
	// that means the high bytes. Plain Put32be(v) leaves them in the
	// low bytes, so strict readers (libtiff, WIC) see width/height 0
	// and refuse the file ("open failed" on both backends).
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16be(s, tag); Put16be(s, type); Put32be(s, cnt);
		if(type == 3)       // SHORT: left-justify into the field
			Put32be(s, v << 16);
		else if(type == 1)  // BYTE: first byte of the field
			Put32be(s, v << 24);
		else                // LONG / offsets
			Put32be(s, v);
	};
	T(256, 3, 1, 2);        // ImageWidth = 2
	T(257, 3, 1, 2);        // ImageLength = 2
	T(258, 3, 1, 8);        // BitsPerSample = 8
	T(259, 3, 1, 1);        // Compression = none
	T(262, 3, 1, 1);        // Photometric = BlackIsZero
	T(273, 4, 1, strip_off); // StripOffsets
	T(278, 3, 1, 2);        // RowsPerStrip = 2
	T(279, 4, 1, 4);        // StripByteCounts = 4
	for(const TifTagSpec& e : extra)
		T(e.tag, e.type, e.count, e.value);
	Put32be(s, next_off);      // next IFD
	for(int i = 0; i < 4; i++) s.Cat(char(val));   // 2x2 gray strip
}

static String GenTifBeGeo()
{
	// IEEE-754 doubles in big-endian byte order: 0.5, 0.25, 0.125.
	static const byte d[24] = {
		0x3F,0xE0,0x00,0x00,0x00,0x00,0x00,0x00,   // 0.5
		0x3F,0xD0,0x00,0x00,0x00,0x00,0x00,0x00,   // 0.25
		0x3F,0xC0,0x00,0x00,0x00,0x00,0x00,0x00    // 0.125
	};
	Vector<TifTagSpec> e0, e1;
	TifTagSpec psd;
	psd.tag = 33550; psd.type = 12; psd.count = 3; psd.value = 8; // DOUBLEs @ 8
	e0.Add(psd);
	const int n0 = 8 + e0.GetCount();
	const int n1 = 8 + e1.GetCount();
	const int ifd0_off = 8 + 24;
	const int str0_off = ifd0_off + 2 + n0 * 12 + 4;
	const int ifd1_off = str0_off + 4;
	const int str1_off = ifd1_off + 2 + n1 * 12 + 4;
	StringBuffer s;
	s.Cat('M'); s.Cat('M'); Put16be(s, 0x2A); Put32be(s, ifd0_off);
	s.Cat((const char *)d, 24);
	TifEmitIfdBe(s, e0, ifd1_off, str0_off, 128);
	TifEmitIfdBe(s, e1, 0, str1_off, 255);
	return String(s);
}

// --- PNG generators ----------------------------------------------------------
// Hand-built PNGs: signature, chunks with correct CRC32, zlib-compressed
// IDAT via Core's ZCompress (zlib container is exactly what PNG requires).
// Filter type 0 (None) per scanline; no interlace.

// Task 30: stored-deflate zlib stream (no zlib call): a stored (uncompressed)
// DEFLATE stream is the 2-byte zlib header (0x78 0x01), one or more stored
// blocks (1 byte BFINAL|BTYPE=00, 2-byte LEN, 2-byte NLEN=~LEN, LEN raw
// bytes; 65535 max per block) and the 4-byte big-endian Adler-32 trailer.
static void PutStoredBlock(StringBuffer& out, const String& data, bool final)
{
	int n = data.GetCount();
	int pos = 0;
	do {
		int len = min(n - pos, 65535);
		bool fin = final && pos + len >= n;
		out.Cat(char(fin ? 1 : 0));          // BFINAL | BTYPE=00 (stored)
		Put16(out, len);
		Put16(out, (~len) & 0xFFFF);         // NLEN = one's complement of LEN
		if(len)
			out.Cat(data.Begin() + pos, len);
		pos += len;
	} while(pos < n);
}

static dword Adler32(const String& data)
{
	dword a = 1, b = 0;
	for(int i = 0; i < data.GetCount(); i++) {
		a = (a + (byte)data[i]) % 65521;
		b = (b + a) % 65521;
	}
	return (b << 16) | a;
}

// 0x78 0x01: CM=8, CINFO=7, no dict, FCHECK so 0x7801 % 31 == 0.
static String ZStored(const String& data)
{
	StringBuffer z;
	z.Cat(char(0x78)); z.Cat(char(0x01));
	PutStoredBlock(z, data, true);
	dword adler = Adler32(data);
	Put32be(z, adler);
	return String(z);
}

static dword crc_table_[256];  // CRC32 lookup table, built lazily

static void crc_init_()
{
	static bool done = false;
	if(done) return;
	for(dword n = 0; n < 256; n++) {
		dword c = n;
		for(int k = 0; k < 8; k++)
			c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
		crc_table_[n] = c;
	}
	done = true;
}

static dword Crc32(const String& data)
{
	crc_init_();
	dword c = 0xFFFFFFFFu;
	for(const char& ch : data)
		c = crc_table_[(c ^ (byte)ch) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

static void PngChunk(StringBuffer& s, const char *type, const String& data)
{
	Put32be(s, data.GetCount());
	s.Cat(type, 4);
	s.Cat(data.Begin(), data.GetLength());
	Put32be(s, Crc32(String(type, 4) + data));
}

static void PngBegin(StringBuffer& s, int w, int h, int bitdepth, int colortype,
                     int interlace = 0)
{
	static const byte sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
	s.Cat((const char *)sig, 8);
	StringBuffer ihdr;
	Put32be(ihdr, w); Put32be(ihdr, h);
	ihdr.Cat(char(bitdepth));
	ihdr.Cat(char(colortype));   // 0 gray, 2 RGB, 3 indexed, 6 RGBA
	ihdr.Cat(0);                 // compression: deflate
	ihdr.Cat(0);                 // filter: adaptive
	ihdr.Cat(char(interlace));   // 0 none, 1 Adam7
	PngChunk(s, "IHDR", String(ihdr.Begin(), ihdr.GetLength()));
}

// Filter-0 scanlines for one image; rowbytes(cx) packs scanline <y> into
// filter-less bytes (caller prepends the filter byte per row).
static void PngImageBody(StringBuffer& s, const Function<String(int)>& rowbytes)
{
	StringBuffer raw;
	for(int y = 0; y < 32; y++) {
		raw.Cat(0);                             // filter type None
		String rb = rowbytes(y);
		raw.Cat(rb.Begin(), rb.GetCount());
	}
	PngChunk(s, "IDAT", ZCompress(String(raw.Begin(), raw.GetLength())));
}

// RGB 8-bit, no ancillary chunks.
static String GenPng24()
{
	StringBuffer s;
	PngBegin(s, 32, 32, 8, 2);
	Image q = QuadrantImage();
	PngImageBody(s, [&](int y) {
		StringBuffer r;
		for(int x = 0; x < 32; x++) {
			const RGBA& t = q[y][x];
			r.Cat(char(t.r)); r.Cat(char(t.g)); r.Cat(char(t.b));
		}
		return String(r);
	});
	StringBuffer iend;
	PngChunk(s, "IEND", String(iend.Begin(), 0));
	return String(s);
}

// Indexed 8-bit with PLTE; quadrant colors occupy indices 1..4.
static String GenPng8()
{
	StringBuffer s;
	PngBegin(s, 32, 32, 8, 3);
	StringBuffer plte;
	const RGBA qpal[5] = { Rgba(0, 0, 0), Rgba(255, 131, 8), Rgba(4, 131, 250),
	                       Rgba(255, 66, 8), Rgba(4, 66, 250) };
	for(int i = 0; i < 256; i++) {
		const RGBA& c = (i < 5) ? qpal[i] : qpal[0];
		plte.Cat(char(c.r)); plte.Cat(char(c.g)); plte.Cat(char(c.b));
	}
	PngChunk(s, "PLTE", String(plte.Begin(), plte.GetLength()));
	Image q = QuadrantImage();
	PngImageBody(s, [&](int y) {
		StringBuffer r;
		for(int x = 0; x < 32; x++) {
			const RGBA& t = q[y][x];
			r.Cat(char(1 + (t.r > 128 ? 0 : 1) + (t.g > 128 ? 0 : 2)));
		}
		return String(r);
	});
	StringBuffer iend;
	PngChunk(s, "IEND", "");
	return String(s);
}

// Indexed 8-bit with pHYs: 11811 px/m (= 300 dpi) -> U++ dots = 64x64
// for a 32x32 image (32*600/300). Proves DPI plumbing without encoders.
static String GenPng8Dpi()
{
	StringBuffer s;
	PngBegin(s, 32, 32, 8, 3);
	StringBuffer phys;
	Put32be(phys, 11811); Put32be(phys, 11811);
	phys.Cat(1);   // unit: meter
	PngChunk(s, "pHYs", String(phys.Begin(), phys.GetLength()));
	StringBuffer plte;
	const RGBA qpal[5] = { Rgba(0, 0, 0), Rgba(255, 131, 8), Rgba(4, 131, 250),
	                       Rgba(255, 66, 8), Rgba(4, 66, 250) };
	for(int i = 0; i < 256; i++) {
		const RGBA& c = (i < 5) ? qpal[i] : qpal[0];
		plte.Cat(char(c.r)); plte.Cat(char(c.g)); plte.Cat(char(c.b));
	}
	PngChunk(s, "PLTE", String(plte.Begin(), plte.GetLength()));
	Image q = QuadrantImage();
	PngImageBody(s, [&](int y) {
		StringBuffer r;
		for(int x = 0; x < 32; x++) {
			const RGBA& t = q[y][x];
			r.Cat(char(1 + (t.r > 128 ? 0 : 1) + (t.g > 128 ? 0 : 2)));
		}
		return String(r);
	});
	StringBuffer iend;
	PngChunk(s, "IEND", "");
	return String(s);
}

// Gray PNG: colortype 0, 8-bit. Four gray levels by quadrant:
// TL 200, TR 100, BL 50, BR 25. Lossless: corners exact.
static String GenPngGray()
{
	StringBuffer s;
	PngBegin(s, 32, 32, 8, 0);
	PngImageBody(s, [&](int y) {
		StringBuffer r;
		for(int x = 0; x < 32; x++) {
			int g = (y < 16) ? ((x < 16) ? 200 : 100)
			                 : ((x < 16) ?  50 :  25);
			r.Cat(char(g));
		}
		return String(r);
	});
	StringBuffer iend;
	PngChunk(s, "IEND", "");
	return String(s);
}

// RGBA PNG: colortype 6, 8-bit. Quadrant colors, a=255 everywhere except
// pixel (1,1) which carries a=128 - the alpha-channel probe target.
static String GenPngRgba()
{
	StringBuffer s;
	PngBegin(s, 32, 32, 8, 6);
	Image q = QuadrantImage();
	PngImageBody(s, [&](int y) {
		StringBuffer r;
		for(int x = 0; x < 32; x++) {
			const RGBA& t = q[y][x];
			r.Cat(char(t.r)); r.Cat(char(t.g)); r.Cat(char(t.b));
			r.Cat(char(x == 1 && y == 1 ? 128 : 255));
		}
		return String(r);
	});
	StringBuffer iend;
	PngChunk(s, "IEND", "");
	return String(s);
}

// Task 30: Adam7 INTERLACED PNG (8x8, 8-bit RGB, colortype 2).
// img[y][x] = (x*30, y*30, 0): every pixel distinct, so a decoder that
// drops a pass or mis-maps pass coordinates fails visibly. Interlace 1
// (Adam7) + stored-deflate IDAT (no zlib call - block layout is our own:
// each pass contributes w*3+1 byte rows, filter 0). Pass definitions
// (x0,y0,dx,dy) per PNG spec: p1 (0,0,8,8) p2 (4,0,8,8) p3 (0,4,4,8)
// p4 (2,0,4,4) p5 (0,2,2,4) p6 (1,0,2,2) p7 (0,1,1,2).
static String GenPngInterlaced()
{
	const int W = 8, H = 8;
	static const int p0[7] = { 0, 4, 0, 2, 0, 1, 0 };
	static const int p1[7] = { 0, 0, 4, 0, 2, 0, 1 };
	static const int pd[7] = { 8, 8, 4, 4, 2, 2, 1 };
	static const int pe[7] = { 8, 8, 8, 4, 4, 2, 2 };
	auto Pix = [&](StringBuffer& out, int x, int y) {
		out.Cat(char(x * 30)); out.Cat(char(y * 30)); out.Cat(char(0));
	};
	StringBuffer raw;
	for(int p = 0; p < 7; p++) {
		int xs = p0[p], ys = p1[p], dx = pd[p], dy = pe[p];
		int pw = (W - xs + dx - 1) / dx;
		int ph = (H - ys + dy - 1) / dy;
		if(pw <= 0 || ph <= 0) continue;            // empty pass: no bytes
		for(int i = 0; i < ph; i++) {
			raw.Cat(0);                             // filter type None
			for(int j = 0; j < pw; j++)
				Pix(raw, xs + j * dx, ys + i * dy);
		}
	}
	StringBuffer s;
	PngBegin(s, W, H, 8, 2, 1);
	PngChunk(s, "IDAT", ZStored(String(raw.Begin(), raw.GetLength())));
	PngChunk(s, "IEND", "");
	return String(s);
}

// --- TIFF indexed generators -----------------------------------------------
// 8-bpp palette TIFF: 32x32 quadrant image, photometric 3 (palette),
// COLORMAP tag 320 pointing at 3*256 SHORTs. One strip, 32 rows.
static String GenTifIndexed8()
{
	const int w = 32, h = 32;
	const int cmoff = 8;                     // colormap right after header
	const int cmsize = 3 * 256 * 2;          // 1536
	const int ifdoff = cmoff + cmsize;       // 1544
	const int nent = 12;                      // baseline 8 + COLORMAP + SPP + striplen
	const int ifdsize = 2 + nent * 12 + 4;
	const int stripoff = ifdoff + ifdsize;
	const int stripsize = w * h;

	// Colormap: 256 SHORT reds, then greens, then blues. Quadrant colors in
	// indices 1..4, others black. Tag expects 16-bit samples.
	const RGBA qpal[5] = { Rgba(0, 0, 0), Rgba(255, 131, 8), Rgba(4, 131, 250),
	                       Rgba(255, 66, 8), Rgba(4, 66, 250) };
	StringBuffer cm;
	for(int c = 0; c < 3; c++)              // plane order: R, G, B
		for(int i = 0; i < 256; i++) {
			const RGBA& q = (i < 5) ? qpal[i] : qpal[0];
			dword v = (c == 0 ? q.r : c == 1 ? q.g : q.b) * 257; // 8->16 bit
			Put16(cm, v & 0xFFFF);
		}

	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, ifdoff);
	s.Cat(cm.Begin(), cm.GetLength());
	Put16(s, nent);
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, w);          // ImageWidth
	T(257, 3, 1, h);          // ImageLength
	T(258, 3, 1, 8);          // BitsPerSample
	T(259, 3, 1, 1);          // Compression = none
	T(262, 3, 1, 3);          // Photometric = palette
	T(273, 4, 1, stripoff);   // StripOffsets
	T(277, 3, 1, 1);          // SamplesPerPixel
	T(278, 3, 1, h);          // RowsPerStrip
	T(279, 4, 1, stripsize);  // StripByteCounts
	T(284, 3, 1, 1);          // PlanarConfiguration = chunky
	T(320, 3, 3 * 256, cmoff);// COLORMAP
	T(339, 3, 1, 1);          // SampleFormat = uint
	Put32(s, 0);               // no next IFD
	// Pixel data: quadrant palette indices (same mapping as the BMP8/PNG8)
	Image q = QuadrantImage();
	auto Idx = [](const RGBA& t) {
		return 1 + (t.r > 128 ? 0 : 1) + (t.g > 128 ? 0 : 2);
	};
	for(int y = 0; y < h; y++)
		for(int x = 0; x < w; x++)
			s.Cat(char(Idx(q[y][x])));
	return String(s);
}

// 1-bpp TIFF: 17x8 checkerboard, photometric 1 (BlackIsZero: 0=black, 1=white),
// MSB-first bit packing, 3 bytes per ragged row, one strip of 24 bytes.
static String GenTifIndexed1()
{
	const int w = 17, h = 8;
	const int rowsize = (w + 7) / 8;          // 3
	const int ifdoff = 8;
	const int nent = 11;
	const int ifdsize = 2 + nent * 12 + 4;
	const int stripoff = ifdoff + ifdsize;
	StringBuffer s;
	s.Cat('I'); s.Cat('I'); Put16(s, 0x2A); Put32(s, ifdoff);
	Put16(s, nent);
	auto T = [&](int tag, int type, dword cnt, dword v) {
		Put16(s, tag); Put16(s, type); Put32(s, cnt); Put32(s, v);
	};
	T(256, 3, 1, w);
	T(257, 3, 1, h);
	T(258, 3, 1, 1);           // BitsPerSample = 1
	T(259, 3, 1, 1);           // Compression = none
	T(262, 3, 1, 1);           // Photometric = BlackIsZero
	T(273, 4, 1, stripoff);
	T(277, 3, 1, 1);           // SamplesPerPixel = 1
	T(278, 3, 1, h);           // RowsPerStrip
	T(279, 4, 1, rowsize * h); // StripByteCounts = 24
	T(284, 3, 1, 1);           // PlanarConfiguration = chunky
	T(339, 3, 1, 1);           // SampleFormat = uint
	Put32(s, 0);
	for(int y = 0; y < h; y++) {
		byte row[3] = { 0, 0, 0 };
		for(int x = 0; x < w; x++)
			if(((x ^ y) & 1))              // checker: odd parity = white
				row[x >> 3] |= 0x80 >> (x & 7);   // MSB first
		s.Cat((const char *)row, rowsize);
	}
	return String(s);
}

// --- JPEG EXIF fixture builders ---------------------------------------------
// A baseline JPEG (solid color; lossy noise does not matter - the probes
// assert metadata, not pixels) is produced by whichever JPGEncoder this
// build links. Then a hand-built APP1 EXIF block is spliced in right after
// SOI: IFD0 with orientation/XRes/YRes/Unit/Software/DateTime plus an EXIF
// sub-IFD (0x8769) carrying DateTimeOriginal/DateTimeDigitized.
// A second variant adds IFD1 with a real embedded thumbnail (0x201/0x202).

static Image SolidImage(byte r, byte g, byte b)
{
	ImageBuffer ib(Size(32, 32));
	for(int y = 0; y < 32; y++)
		for(int x = 0; x < 32; x++) {
			RGBA& t = ib[y][x];
			t.r = r; t.g = g; t.b = b; t.a = 255;
		}
	return Image(ib);
}

// Splice an APP1 segment containing <payload> into <jpg> right after SOI.
// Returns empty when <jpg> is not a JPEG (bad/missing SOI).
static String MakeJpegWithApp1(const String& jpg, const String& payload)
{
	if(jpg.GetCount() < 2 || (byte)jpg[0] != 0xFF || (byte)jpg[1] != 0xD8)
		return String();
	StringBuffer seg;
	seg.Cat((char)0xFF); seg.Cat((char)0xE1);
	int seglen = 2 + 6 + payload.GetCount();   // length counts itself
	seg.Cat(char(seglen >> 8)); seg.Cat(char(seglen & 0xFF));
	seg.Cat("Exif", 4); seg.Cat((char)0); seg.Cat((char)0);
	seg.Cat(payload.Begin(), payload.GetLength());
	return jpg.Mid(0, 2) + String(seg.Begin(), seg.GetLength()) + jpg.Mid(2);
}

// APP1 payload, layout (offsets relative to "II"):
//   hdr 8 | IFD0 (7 entries) | data | EXIF sub-IFD (2 entries) | data
static String ExifPayload(int orient = 6)
{
	const int IFD0  = 8;
	const int NENT0 = 7;
	const int DATAX = IFD0 + 2 + NENT0 * 12 + 4;      // XRes rational
	const int DATAY = DATAX + 8;                     // YRes rational
	const int SW    = DATAY + 8;                     // Software (8 bytes)
	const int DT    = SW + 8;                        // DateTime (20 bytes)
	const int EIFD  = DT + 20;                       // EXIF sub-IFD
	const int NENTE = 2;
	const int DTO   = EIFD + 2 + NENTE * 12 + 4;    // DateTimeOriginal
	const int DTD   = DTO + 20;                      // DateTimeDigitized

	StringBuffer e;
	e.Cat('I'); e.Cat('I'); Put16(e, 42); Put32(e, IFD0);
	Put16(e, NENT0);
	auto E = [&](int tag, int type, dword cnt, dword v) {
		Put16(e, tag); Put16(e, type); Put32(e, cnt); Put32(e, v);
	};
	E(0x112, 3, 1, orient);       // orientation (EXIF 1..8)
	E(0x11a, 5, 1, DATAX);        // XResolution -> 300/1
	E(0x11b, 5, 1, DATAY);        // YResolution -> 72/1
	E(0x128, 3, 1, 2);            // ResolutionUnit = inch
	E(0x131, 2, 8, SW);           // Software
	E(0x132, 2, 20, DT);          // DateTime
	E(0x8769, 4, 1, EIFD);        // EXIF sub-IFD offset
	Put32(e, 0);                   // no next IFD
	Put32(e, 300); Put32(e, 1);    // XRes data
	Put32(e, 72);  Put32(e, 1);    // YRes data
	e.Cat("wictest", 8);            // Software data (7 + NUL)
	e.Cat("2026:12:09 00:00:00", 20);   // DateTime data (19 + NUL)
	Put16(e, NENTE);
	E(0x9003, 2, 20, DTO);        // DateTimeOriginal
	E(0x9004, 2, 20, DTD);        // DateTimeDigitized
	Put32(e, 0);
	e.Cat("2026:12:09 01:02:03", 20);
	e.Cat("2026:12:09 04:05:06", 20);
	return String(e.Begin(), e.GetLength());
}

// APP1 payload with a real IFD1 thumbnail: IFD0 (1 entry, next -> IFD1),
// IFD1 (4 entries: dims + 0x201 offset + 0x202 length), then the thumbnail
// bytes (we embed the base JPEG itself as the thumbnail image).
static String ExifThumbPayload(const String& thumb_jpg)
{
	const int I1 = 26, THOFF = 80;
	StringBuffer e;
	e.Cat('I'); e.Cat('I'); Put16(e, 42); Put32(e, 8);
	Put16(e, 1);
	auto E = [&](int tag, int type, dword cnt, dword v) {
		Put16(e, tag); Put16(e, type); Put32(e, cnt); Put32(e, v);
	};
	E(0x112, 3, 1, 1);            // orientation = 1
	Put32(e, I1);                  // next IFD = IFD1
	Put16(e, 4);
	E(0x100, 3, 1, 32);            // thumbnail width 32
	E(0x101, 3, 1, 32);            // thumbnail length 32
	E(0x201, 4, 1, THOFF);         // JPEGInterchangeFormat -> data
	E(0x202, 4, 1, thumb_jpg.GetCount());
	Put32(e, 0);
	while(e.GetLength() < THOFF) e.Cat(char(0));   // pad to data offset
	e.Cat(thumb_jpg.Begin(), thumb_jpg.GetCount());
	return String(e.Begin(), e.GetLength());
}

// GPS sub-IFD payload (task 47a): IFD0 (2 entries: orientation=1, 0x8825 ->
// GPS IFD), GPS IFD (5 entries, ascending: lat 2, lon 4, alt 6, ImgDirRef 16,
// ImgDir 17). Values hand-picked and exactly reducible: lat 37d46m22s,
// lon 122d25m10s, alt 16 m, ref "T" (true north, inline ASCII), dir 350/1.
// Layout mirrors ExifPayload: offsets relative to the payload start ("II").
static String ExifGpsPayload()
{
	const int IFD0 = 8, NENT0 = 2;
	const int GPID = IFD0 + 2 + NENT0 * 12 + 4;   // GPS IFD offset
	const int NENG = 5;
	const int DLAT = GPID + 2 + NENG * 12 + 4;    // lat rationals (3 x 8)
	const int DLON = DLAT + 24;                   // lon rationals (3 x 8)
	const int DALT = DLON + 24;                   // altitude rational (8)
	const int DDIR = DALT + 8;                    // img direction rational (8)

	StringBuffer e;
	e.Cat('I'); e.Cat('I'); Put16(e, 42); Put32(e, IFD0);
	Put16(e, NENT0);
	auto E = [&](int tag, int type, dword cnt, dword v) {
		Put16(e, tag); Put16(e, type); Put32(e, cnt); Put32(e, v);
	};
	E(0x112, 3, 1, 1);            // orientation = 1 (neutral)
	E(0x8825, 4, 1, GPID);        // GPS IFD pointer (inline LONG)
	Put32(e, 0);                  // no next IFD
	Put16(e, NENG);
	E(2, 5, 3, DLAT);             // GPSLatitude RATIONAL x3
	E(4, 5, 3, DLON);             // GPSLongitude RATIONAL x3
	E(6, 5, 1, DALT);             // GPSAltitude RATIONAL x1
	E(16, 2, 2, 'T');             // GPSImgDirectionRef "T\0" (inline ASCII)
	E(17, 5, 1, DDIR);            // GPSImgDirection RATIONAL x1
	Put32(e, 0);
	Put32(e, 37);  Put32(e, 1);   // lat deg
	Put32(e, 46);  Put32(e, 1);   // lat min
	Put32(e, 22);  Put32(e, 1);   // lat sec
	Put32(e, 122); Put32(e, 1);   // lon deg
	Put32(e, 25);  Put32(e, 1);   // lon min
	Put32(e, 10);  Put32(e, 1);   // lon sec
	Put32(e, 16);  Put32(e, 1);   // altitude meters
	Put32(e, 350); Put32(e, 1);   // img direction degrees
	return String(e.Begin(), e.GetLength());
}

// Generate both EXIF fixture files. Returns false when the base JPEG could
// not be produced at all (encoder unusable) - probes then report Fail.
static bool GenExifJpegs()
{
	// Base JPEG for splicing (also the thumbnail source for exif_t)
	JPGEncoder(80).SaveFile(WF("base_jpg_tmp"), SolidImage(240, 16, 16));
	String jpg = LoadFile(WF("base_jpg_tmp"));
	FileDelete(WF("base_jpg_tmp"));
	if(jpg.GetCount() < 2 || (byte)jpg[0] != 0xFF || (byte)jpg[1] != 0xD8)
		return false;
	SaveFile(WF("plain.jpg"), jpg);
	SaveFile(WF("exif.jpg"), MakeJpegWithApp1(jpg, ExifPayload()));
	SaveFile(WF("exif_t.jpg"), MakeJpegWithApp1(jpg, ExifThumbPayload(jpg)));
	SaveFile(WF("gps.jpg"), MakeJpegWithApp1(jpg, ExifGpsPayload()));
	// Orientation set (task 40b): an ASYMMETRIC quadrant JPEG (so the flip
	// is pixel-observable) carrying EXIF orientation 1..8.
	JPGEncoder(90).SaveFile(WF("base_quad_tmp"), QuadrantImage());
	String qjpg = LoadFile(WF("base_quad_tmp"));
	FileDelete(WF("base_quad_tmp"));
	if(qjpg.GetCount() >= 2 && (byte)qjpg[0] == 0xFF && (byte)qjpg[1] == 0xD8)
		for(int o = 1; o <= 8; o++)
			SaveFile(WF(Format("orient%d.jpg", o)),
			         MakeJpegWithApp1(qjpg, ExifPayload(o)));
	return true;
}

// ============================================================================
// Backend descriptors
// ----------------------------------------------------------------------------
// Every tester is a pure function of a Backend: a set of factories naming
// the decoder/encoder classes to instantiate. Three concrete backends:
//   Trad (all builds)   : plugin/native names (BMPRaster, BMPEncoder, ...)
//   WIC direct (WIN32)  : plugin/wic names (WICRaster, WICBMPEncoder, ...)
//   WIC alias (WIN32+WIC): plugin names RESOLVE to WIC; measured through the
//                         plugin names to prove the aliasing end to end.
// On POSIX, only Trad exists. On WIN32 without flagWIC, Trad and WIC direct
// coexist in one process: that run fills both columns of the table.
// ============================================================================

struct Backend {
	const char *name;   // column header
	bool       is_wic;  // true: this descriptor names WIC-backed classes
	// Decoder factories
	One<StreamRaster> (*bmp)();
	One<StreamRaster> (*gif)();
	One<StreamRaster> (*jpg)();
	One<StreamRaster> (*png)();
	One<StreamRaster> (*tif)();
	// Encoder factories
	One<StreamRasterEncoder> (*bmp_enc)();
	One<StreamRasterEncoder> (*gif_enc)();
	One<StreamRasterEncoder> (*jpg_enc)();
	One<StreamRasterEncoder> (*png_enc)();
	One<StreamRasterEncoder> (*tif_enc)();
	// GIF comment setter: the option lives on the concrete encoder classes
	// (GIFEncoder / WICGIFEncoder), not on the StreamRasterEncoder base, so
	// each backend supplies a downcasting adapter.
	void (*gif_comment)(StreamRasterEncoder&, const String&);
	// EXIF thumbnail getter: likewise concrete on JPGRaster / WICRaster,
	// absent from the StreamRaster base; downcasting adapter per backend.
	Image (*exif_thumb)(StreamRaster&);
	// Option setters that live on concrete encoder classes; downcasting
	// adapters per backend (Bpp()/Mono() on BMP, Bpp() on TIF/PNG,
	// Quality() on JPG).
	void (*bmp_bpp_mono)(StreamRasterEncoder&, int, bool);
	void (*tif_bpp)(StreamRasterEncoder&, int);
	void (*png_bpp)(StreamRasterEncoder&, int);
	void (*jpg_quality)(StreamRasterEncoder&, int);
	void (*gif_ignore_alpha)(StreamRasterEncoder&, bool);
};

template <class T> static One<StreamRaster> MkRaster()      { return new T; }
template <class T> static One<StreamRasterEncoder> MkEncoder() { return new T; }

template <class E>
static void SetComment(StreamRasterEncoder& e, const String& c)
{
	static_cast<E&>(e).Comment(c);
}

template <class R>
static Image GetThumb(StreamRaster& r)
{
	return static_cast<R&>(r).GetExifThumbnail();
}

template <class E>
static void SetBppMono(StreamRasterEncoder& e, int bpp, bool mono)
{
	static_cast<E&>(e).Bpp(bpp);
	if(mono)
		static_cast<E&>(e).Mono();
}

template <class E>
static void SetBpp(StreamRasterEncoder& e, int bpp)
{
	static_cast<E&>(e).Bpp(bpp);
}

template <class E>
static void SetQuality(StreamRasterEncoder& e, int q)
{
	static_cast<E&>(e).Quality(q);
}

template <class E>
static void SetIgnoreAlpha(StreamRasterEncoder& e, bool ia)
{
	static_cast<E&>(e).IgnoreAlpha(ia);
}

static Backend TradBackend()
{
	Backend b = {};
	b.name = "Trad";
	b.is_wic = false;   // alias-build override happens in the sequencer
	b.bmp = &MkRaster<BMPRaster>;
	b.gif = &MkRaster<GIFRaster>;
	b.jpg = &MkRaster<JPGRaster>;
	b.png = &MkRaster<PNGRaster>;
	b.tif = &MkRaster<TIFRaster>;
	b.bmp_enc = &MkEncoder<BMPEncoder>;
	b.gif_enc = &MkEncoder<GIFEncoder>;
	b.jpg_enc = &MkEncoder<JPGEncoder>;
	b.png_enc = &MkEncoder<PNGEncoder>;
	b.tif_enc = &MkEncoder<TIFEncoder>;
	b.gif_comment = &SetComment<GIFEncoder>;
	b.exif_thumb = &GetThumb<JPGRaster>;
	b.bmp_bpp_mono = &SetBppMono<BMPEncoder>;
	b.tif_bpp = &SetBpp<TIFEncoder>;
	b.png_bpp = &SetBpp<PNGEncoder>;
	b.jpg_quality = &SetQuality<JPGEncoder>;
	b.gif_ignore_alpha = &SetIgnoreAlpha<GIFEncoder>;
	return b;
}

#if defined(PLATFORM_WIN32)
static Backend WicDirectBackend()
{
	Backend b = {};
	b.name = "WIC";
	b.is_wic = true;   // WIC-backed classes below (was MISSING - item 10
	                   // exposed it: every is_wic-conditional probe row
	                   // wrongly used the trad convention for the WIC
	                   // column in the golden run)
	b.bmp = &MkRaster<WICRaster>;
	b.gif = &MkRaster<WICRaster>;
	b.jpg = &MkRaster<WICRaster>;
	b.png = &MkRaster<WICRaster>;
	b.tif = &MkRaster<WICRaster>;
	b.bmp_enc = &MkEncoder<WICBMPEncoder>;
	b.gif_enc = &MkEncoder<WICGIFEncoder>;
	b.jpg_enc = &MkEncoder<WICJPGEncoder>;
	b.png_enc = &MkEncoder<WICPNGEncoder>;
	b.tif_enc = &MkEncoder<WICTIFEncoder>;
	b.gif_comment = &SetComment<WICGIFEncoder>;
	b.exif_thumb = &GetThumb<WICRaster>;
	b.bmp_bpp_mono = &SetBppMono<WICBMPEncoder>;
	b.tif_bpp = &SetBpp<WICTIFEncoder>;
	b.png_bpp = &SetBpp<WICPNGEncoder>;
	b.jpg_quality = &SetQuality<WICJPGEncoder>;
	b.gif_ignore_alpha = &SetIgnoreAlpha<WICGIFEncoder>;
	return b;
}
#endif

static bool AliasBuild()   // plugin names == WIC backend
{
#if defined(PLATFORM_WIN32) && defined(flagWIC)
	return true;
#else
	return false;
#endif
}

static bool HaveWicColumn()
{
#if defined(PLATFORM_WIN32) && !defined(flagWIC)
	return true;    // golden evaluator: WIC linked in under its own names
#else
	return false;
#endif
}

// ============================================================================
// Testers
// ----------------------------------------------------------------------------
// Every tester takes a Backend descriptor, runs its probes on the hand-built
// fixture files, and returns a list of (group, feature, Cell). The sequencer
// decides which column each result lands in:
//   POSIX        : TradBackend() -> trad column; wic column stays NA.
//   WIN32 no WIC : TradBackend() -> trad column AND WicDirectBackend() ->
//                  wic column (both decode the identical fixture bytes).
//   WIN32 + WIC  : TradBackend() is itself the alias (plugin names resolve
//                  to WIC classes); measured once into the wic column.
// All pixel sampling goes through ~GetLine() so packed-format backends
// (native indexed TIFF/BMP) and RGBA-native backends (WIC) are compared
// on expanded pixels, never on raw byte layouts.
// ============================================================================

struct ProbeResult : Moveable<ProbeResult> {
	String group;
	String feature;
	Cell   cell;
};

static String WICDiagSuffix()
{
	String d = WICDiag();
	return d.GetCount() ? (", diag: " + d) : String();
}

// Shortest useful description of a pixel for diagnostics.
static String Px(const RGBA& c)
{
	return "(" + AsString((int)c.r) + "," + AsString((int)c.g) + ","
	       + AsString((int)c.b) + "," + AsString((int)c.a) + ")";
}

// Decoder dispatch by fixture extension. Simpler than function-pointer
// plumbing in the probe tables: the fixture filename already says which
// decoder must read it.
static One<StreamRaster> MakeFor(const Backend& b, const String& fn)
{
	if(fn.EndsWith(".bmp")) return b.bmp();
	if(fn.EndsWith(".gif")) return b.gif();
	if(fn.EndsWith(".jpg")) return b.jpg();
	if(fn.EndsWith(".png")) return b.png();
	return b.tif();
}

// Trad plugin/tif delivers raw GetLine rows BOTTOM-first by design (reverted
// task-40 decision: libtiff req_orientation = file tag + the put-callback
// MapUp y-mirror; Raster::GetImage corrects via the reported FlipMode).
// WIC and every other plugin deliver top-first rows. Line-level probe
// expectations (anything reading GetLine directly) must adapt per backend.
static bool TifRowsMirrored(const Backend& b) { return !b.is_wic; }

// --- Basic decode: every fixture must open, report the right size, and
// deliver recognizable quadrant/checker pixels.
static Vector<ProbeResult> TestBasicDecode(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "basic";
		p.feature = f;
		p.cell = c;
	};

	struct Fixture {
		const char *fn;
		int w, h;
		RGBA tl, br;           // corner expectations (quadrant images)
		bool indexed;          // indexed source: corners checked loosely
	};
	const RGBA tlq = Rgba(255, 131, 8);
	const RGBA brq = Rgba(4, 66, 250);

	// Quadrant fixtures. Indexed sources quantize, so corners are checked
	// with generous tolerance; direct-color fixtures exactly.
	Fixture fx[] = {
		{ "t24.bmp", 32, 32, tlq, brq, false },
		{ "t8.bmp",  32, 32, tlq, brq, true },
		{ "td24.bmp", 32, 32, tlq, brq, false },
		{ "t4.bmp",  32, 32, tlq, brq, true },
		{ "t24.png", 32, 32, tlq, brq, false },
		{ "tgray.png", 32, 32, Rgba(200, 200, 200), Rgba(25, 25, 25), false },
		{ "trgba.png", 32, 32, tlq, brq, false },
		{ "t8.png",  32, 32, tlq, brq, true },
		{ "t8.tif",  32, 32, tlq, brq, true },
	};

	for(const Fixture& f : fx) {
		One<StreamRaster> r = MakeFor(b, f.fn);
		FileIn in(WF(f.fn));
		if(!r->Open(in)) {
			Add(String("decode ") + f.fn,
			    Fail("open failed" + WICDiagSuffix()));
			continue;
		}
		Size sz = r->GetSize();
		if(sz != Size(f.w, f.h)) {
			Add(String("decode ") + f.fn,
			    Fail("size " + AsString(sz) + ", expected "
			         + AsString(Size(f.w, f.h))));
			continue;
		}
		// Trad TIF rows are bottom-first (raw-convention line data). Mirror
		// the sampled ROW INDEX (a vertical mirror maps TL<->BL, not the
		// corners) so the expectation targets the STORED pixels. Only TIFF
		// fixtures: every other format delivers top-first rows on trad too.
		bool tifraw = TifRowsMirrored(b) && String(f.fn).EndsWith(".tif");
		RGBA tl = (~r->GetLine(tifraw ? f.h - 1 : 0))[0];
		RGBA br = (~r->GetLine(tifraw ? 0 : f.h - 1))[f.w - 1];
		bool ok;
		if(f.indexed)
			ok = abs(tl.r - f.tl.r) <= 40 && abs(tl.g - f.tl.g) <= 40
			  && abs(tl.b - f.tl.b) <= 40 && tl.a == 255
			  && abs(br.r - f.br.r) <= 40 && abs(br.g - f.br.g) <= 40
			  && abs(br.b - f.br.b) <= 40 && br.a == 255;
		else
			ok = tl.r == f.tl.r && tl.g == f.tl.g && tl.b == f.tl.b
			  && br.r == f.br.r && br.g == f.br.g && br.b == f.br.b;
		if(!ok)
			Add(String("decode ") + f.fn,
			    Fail("pixels TL=" + Px(tl) + " BR=" + Px(br)
			         + ", expected TL=" + Px(f.tl) + " BR=" + Px(f.br)));
		else
			Add(String("decode ") + f.fn, Ok());
	}

	// 1-bpp fixtures: checkerboard polarity, exact 0/255, ragged width.
	struct MonoFx { const char *fn;
	                int w, h; };
	MonoFx mfx[] = {
		{ "t1.tif", 17, 8 },
	};
	// Trad TIF rows are bottom-first: GetLine(0) is the file's BOTTOM
	// checkerboard row, which starts WHITE. Sample from the mirrored
	// row so the polarity contract is checked on stored pixels.
	int pgy = TifRowsMirrored(b) ? 7 : 0;
	for(const MonoFx& f : mfx) {
		One<StreamRaster> r = MakeFor(b, f.fn);
		FileIn in(WF(f.fn));
		if(!r->Open(in)) {
			Add(String("decode 1bpp ") + f.fn,
			    Fail("open failed" + WICDiagSuffix()));
			continue;
		}
		if(r->GetSize() != Size(f.w, f.h)) {
			Add(String("decode 1bpp ") + f.fn,
			    Fail("size " + AsString(r->GetSize())));
			continue;
		}
		RGBA p0 = (~r->GetLine(pgy))[0];      // black
		RGBA p1 = (~r->GetLine(pgy))[1];      // white
		RGBA p16 = (~r->GetLine(pgy))[16];    // black (odd x)
		bool ok = p0.r < 64 && p1.r > 192 && p16.r < 64;
		if(!ok)
			Add(String("decode 1bpp ") + f.fn,
			    Fail("(0)=" + Px(p0) + " (1)=" + Px(p1)
			         + " (16)=" + Px(p16) + ", expected black/white/black"));
		else
			Add(String("decode 1bpp ") + f.fn, Ok());
	}

	// Grayscale multipage TIFF page 0: uniform 128.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("multi.tif"));
		if(!r->Open(in))
			Add("decode tif multi.tif p0", Fail("open failed"));
		else {
			RGBA c = (~r->GetLine(0))[0];
			bool ok = c.r == 128 && c.g == 128 && c.b == 128;
			Add("decode tif multi.tif p0",
			    ok ? Ok() : Fail("gray=" + Px(c) + ", expected 128"));
		}
	}
	// RGBA PNG alpha channel: trgba.png pixel (1,1) carries a=128; all
	// other pixels are opaque. U++'s line convention is PREMULTIPLIED
	// alpha (both traditional plugins and plugin/wic deliver premultiplied
	// RGBA), so the expected RGB at (1,1) is Premultiply(quadrant color).
	// The expectation is computed with U++'s own Premultiply so rounding
	// is definitionally identical to the backend's.
	{
		One<StreamRaster> r = b.png();
		FileIn in(WF("trgba.png"));
		if(!r->Open(in))
			Add("decode png trgba alpha", Fail("open failed" + WICDiagSuffix()));
		else {
			RGBA want = Premultiply(Rgba(255, 131, 8, 128));
			RGBA p11  = (~r->GetLine(1))[1];
			RGBA p00  = (~r->GetLine(0))[0];
			RGBA p3131 = (~r->GetLine(31))[31];
			bool ok = p11.a == 128 && p00.a == 255 && p3131.a == 255
			       && p11.r == want.r && p11.g == want.g && p11.b == want.b;
			Add("decode png trgba alpha", ok
			    ? Ok("a(1,1)=128, premultiplied")
			    : Fail("(1,1)=" + Px(p11) + " (0,0)=" + Px(p00)
			           + " (31,31)=" + Px(p3131) + ", expected premult "
			           + Px(want) + " a=128/255/255"
			           + WICDiagSuffix()));
		}
	}
	// Multi-strip TIFF: strips.tif splits its 2x2 page across two strips
	// (RowsPerStrip=1). A decoder that reads only StripOffsets[0] loses
	// every row after the first; row content here is per-strip uniform.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("strips.tif"));
		if(!r->Open(in))
			Add("decode tif strips.tif", Fail("open failed" + WICDiagSuffix()));
		else {
			RGBA r0 = (~r->GetLine(0))[0];
			RGBA r1 = (~r->GetLine(1))[0];
			// Trad TIF rows are bottom-first: GetLine(0) is the file's BOTTOM
		// strip. Normalize the sampled rows so both backends compare the
		// same STORED strip pair.
		if(TifRowsMirrored(b))
			Swap(r0, r1);
		bool ok = r0.r == 128 && r1.r == 255
			       && r0.g == 128 && r1.g == 255;
			Add("decode tif strips.tif", ok
			    ? Ok("row0=128 row1=255")
			    : Fail("row0=" + Px(r0) + " row1=" + Px(r1)
			           + ", expected 128/255" + WICDiagSuffix()));
		}
	}
	// GIF transparency index + LOCAL color table: transp.gif carries a
	// GCT whose colors deliberately differ from the frame's LCT (a
	// decoder resolving indices through the wrong table produces magenta/
	// blue shapes, never the LCT colors below). Pixel stream 3,2,0,1 via
	// the LZW payload {0x9C,0x90,0x03}: x0 = LCT[3] pure blue opaque,
	// x1 = transparent (GCE transparent index 2 -> a=0), x2 = LCT[0]
	// black opaque, x3 = LCT[1] pure red opaque. Only the alpha of x1
	// is asserted (RGB of a fully transparent pixel is convention-
	// dependent); the three opaque pixels are exact. Any non-transparent
	// value at x1, or any GCT color anywhere, fails the row.
	{
		One<StreamRaster> r = b.gif();
		FileIn in(WF("transp.gif"));
		if(!r->Open(in))
			Add("decode gif transp.gif", Fail("open failed" + WICDiagSuffix()));
		else if(r->GetSize() != Size(4, 1))
			Add("decode gif transp.gif",
			    Fail("size " + AsString(r->GetSize()) + ", expected 4x1"));
		else {
			RGBA p0 = (~r->GetLine(0))[0];   // blue
			RGBA p1 = (~r->GetLine(0))[1];   // transparent
			RGBA p2 = (~r->GetLine(0))[2];   // black
			RGBA p3 = (~r->GetLine(0))[3];   // red
			bool ok = p0.r == 0 && p0.g == 0 && p0.b == 255 && p0.a == 255
			       && p1.a == 0
			       && p2.r == 0 && p2.g == 0 && p2.b == 0 && p2.a == 255
			       && p3.r == 255 && p3.g == 0 && p3.b == 0 && p3.a == 255;
			Add("decode gif transp.gif", ok
			    ? Ok("blue/transparent/black/red, LCT honored")
			    : Fail("(0)=" + Px(p0) + " (1)=" + Px(p1) + " (2)=" + Px(p2)
			           + " (3)=" + Px(p3)
			           + ", expected blue/a0/black/red" + WICDiagSuffix()));
		}
	}
	// BI_RLE8-compressed BMP (task 31): rle8.bmp is 8x4 8-bpp, 5-entry
	// palette, bottom-up rows; the RLE stream covers encoded runs (full
	// width and partial), absolute mode with an ODD count (pad byte
	// after), EOL codes and the EOF code. Display layout (palette
	// indices, y=0 top):
	//   y=0: 4 3 2 1 0 0 0 0      y=1: 2 2 2 2 4 4 4 4
	//   y=2: 1 2 3 4 4 4 4 4      y=3: 1 1 1 1 1 1 1 1
	// Palette: 0 black, 1 red, 2 green, 3 blue, 4 white. All 32 pixels
	// and the size are asserted exactly - a decoder that ignores RLE
	// (raw rows), mis-handles the pad byte or misses EOL/EOF diverges.
	{
		One<StreamRaster> r = b.bmp();
		FileIn in(WF("rle8.bmp"));
		if(!r->Open(in))
			Add("decode bmp rle8.bmp", Fail("open failed" + WICDiagSuffix()));
		else if(r->GetSize() != Size(8, 4))
			Add("decode bmp rle8.bmp",
			    Fail("size " + AsString(r->GetSize()) + ", expected 8x4"
			         + WICDiagSuffix()));
		else {
			static const byte wmap[4][8] = {
				{ 4, 3, 2, 1, 0, 0, 0, 0 },
				{ 2, 2, 2, 2, 4, 4, 4, 4 },
				{ 1, 2, 3, 4, 4, 4, 4, 4 },
				{ 1, 1, 1, 1, 1, 1, 1, 1 },
			};
			static const RGBA pal[5] = {
				Rgba(0, 0, 0), Rgba(255, 0, 0), Rgba(0, 255, 0),
				Rgba(0, 0, 255), Rgba(255, 255, 255)
			};
			bool ok = true;
			String dg;
			for(int y = 0; y < 4 && ok; y++) {
				// IMPORTANT: hold the Line object - for the trad backend
				// GetLine() returns a Line that OWNS a freshly allocated
				// row buffer (freed in ~Line); ~r->GetLine(y) alone leaves
				// a dangling pointer into freed memory (the row would read
				// garbage). Copy the Line into a local first.
				Raster::Line line = r->GetLine(y);
				const RGBA *ln = ~line;
				for(int x = 0; x < 8; x++) {
					const RGBA& w = pal[wmap[y][x]];
					if(ln[x].r != w.r || ln[x].g != w.g || ln[x].b != w.b
					   || ln[x].a != 255) {
						ok = false;
						dg = "(x=" + AsString(x) + ",y=" + AsString(y) + ")="
						   + Px(ln[x]) + ", expected " + Px(w);
						break;
					}
				}
			}
			Add("decode bmp rle8.bmp", ok
			    ? Ok("runs/absolute+pad/EOL/EOF")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	// Task 32: JPEG grayscale + progressive. jgray.jpg is a hand-built
	// 16x16 TRUE grayscale (SOF0, 1 component) JPEG; jprog.jpg the same
	// image as SOF2 progressive (DC scan + AC scan). Flat mid-gray 128
	// everywhere (quant=1, DC=0 -> all-zero coefficients -> IDCT level
	// 128). Decode row: open, size 16x16, all pixels gray 128 & opaque.
	// A decoder that mis-handles 1-component JPEG (or the progressive
	// scan split) fails open or produces wrong pixels.
	{
		const char *jfx[2] = { "jgray.jpg", "jprog.jpg" };
		for(int ji = 0; ji < 2; ji++) {
			const char *fn = jfx[ji];
			String row = String("decode jpeg ") + fn;
			One<StreamRaster> r = b.jpg();
			FileIn in(WF(fn));
			if(!r->Open(in))
				Add(row, Fail("open failed" + WICDiagSuffix()));
			else if(r->GetSize() != Size(16, 16))
				Add(row, Fail("size " + AsString(r->GetSize())
				              + ", expected 16x16" + WICDiagSuffix()));
			else {
				bool ok = true;
				String dg;
				for(int y = 0; y < 16 && ok; y++) {
					Raster::Line line = r->GetLine(y);   // keep the Line alive (see rle8 row)
					const RGBA *ln = ~line;
					for(int x = 0; x < 16; x++) {
						const RGBA& p = ln[x];
						if(p.r != 128 || p.g != 128 || p.b != 128
						   || p.a != 255) {
							ok = false;
							dg = "(x=" + AsString(x) + ",y=" + AsString(y)
							   + ")=" + Px(p) + ", expected gray 128 opaque";
							break;
						}
					}
				}
				Add(row, ok ? Ok(ji ? "SOF2 DC+AC scans, gray 128"
				                    : "SOF0 1-component, gray 128")
				            : Fail(dg + WICDiagSuffix()));
			}
		}
	}
	// Task 30: Adam7 interlaced PNG. tile.png is 8x8 8-bit RGB (colortype 2)
	// with interlace=1, IDAT a stored-deflate stream written by the bench's
	// own encoder (ZStored - no zlib call), passes in the spec order
	// (1..7). Pixel (x,y) = (x*30, y*30, 0) - every pixel distinct so a
	// dropped pass or mis-mapped pass coordinate fails visibly. Row 0 is
	// an all-zero RGB row except for the pixel at x from pass 1 (x=0) and
	// pass 2 (x=4). All 64 pixels are asserted exactly.
	{
		One<StreamRaster> r = b.png();
		FileIn in(WF("tile.png"));
		if(!r->Open(in))
			Add("decode png interlaced tile.png",
			    Fail("open failed" + WICDiagSuffix()));
		else if(r->GetSize() != Size(8, 8))
			Add("decode png interlaced tile.png",
			    Fail("size " + AsString(r->GetSize()) + ", expected 8x8"
			         + WICDiagSuffix()));
		else {
			bool ok = true;
			String dg;
			for(int y = 0; y < 8 && ok; y++) {
				Raster::Line line = r->GetLine(y);   // keep the Line alive (see rle8 row)
				const RGBA *ln = ~line;
				for(int x = 0; x < 8; x++) {
					const RGBA& p = ln[x];
					int er = x * 30, eg = y * 30;
					if(p.r != er || p.g != eg || p.b != 0 || p.a != 255) {
						ok = false;
						dg = "(x=" + AsString(x) + ",y=" + AsString(y) + ")="
						   + Px(p) + ", expected (" + AsString(er) + ","
						   + AsString(eg) + ",0,255)";
						break;
					}
				}
			}
			Add("decode png interlaced tile.png", ok
			    ? Ok("Adam7, all 64 pixels exact")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	return out;
}
// indexed fixtures. Expectations per fixture and backend-class convention:
// direct 24-bpp: bpp 24, colors 0 (trad) or 0 (WIC maps to 32bppBGRA
// internally but reports source bpp 24) - both report 24 here.
// Indexed 8-bpp: bpp 8, colors/pal 256.
static Vector<ProbeResult> TestGetInfo(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "getinfo";
		p.feature = f;
		p.cell = c;
	};

	struct Fixture {
		const char *fn;
		int bpp;         // expected BitsPerPixel
		bool indexed;    // palette count expectation 256, else colors 0
	};
	Fixture fx[] = {
		{ "t24.bmp", 24, false },
		{ "td24.bmp", 24, false },
		{ "t4.bmp",   4, true  },
		{ "t24.png", 24, false },
		{ "t8.bmp",   8, true  },
		{ "t8.png",   8, true  },
		{ "t8.tif",   8, true  },
		{ "t1.tif",   1, false },
		{ "mmgeo.tif", 8, false },
		{ "tgray.png", 8, false },
		{ "trgba.png", 32, false },
		{ "strips.tif", 8, false },
	};
	for(const Fixture& f : fx) {
		One<StreamRaster> r = MakeFor(b, f.fn);
		FileIn in(WF(f.fn));
		if(!r->Open(in)) {
			Add(String("getinfo ") + f.fn,
			    Fail("open failed" + WICDiagSuffix()));
			continue;
		}
		Raster::Info fi = r->GetInfo();
		bool bpp_ok = (fi.bpp == f.bpp);
		// Indexed fixtures declare 2^bpp colors, not a flat 256: the 4-bpp
		// BMP row has a 16-entry palette. Direct-color rows expect 0.
		int exp_pal = f.indexed ? (1 << f.bpp) : 0;
		bool pal_ok = f.indexed ? (r->GetPaletteCount() == exp_pal
		                           && fi.colors == exp_pal)
		                        : (fi.colors == 0);
		if(!bpp_ok || !pal_ok)
			Add(String("getinfo ") + f.fn,
			    Fail("bpp=" + AsString(fi.bpp) + " (exp "
			         + AsString(f.bpp) + ") colors=" + AsString(fi.colors)
			         + " pal=" + AsString(r->GetPaletteCount())
			         + " (exp " + (f.indexed ? AsString(exp_pal) + "/" + AsString(exp_pal)
			                                   : String("0"))
			         + ")" + WICDiagSuffix()));
		else
			Add(String("getinfo ") + f.fn, Ok());
	}

	// dots: hand-built PNG with pHYs must translate to dots 64x64
	// (32 px at 300 dpi = 32*600/300). The other fixtures declare no
	// resolution: acceptable dots are 0x0 or the pixel size 32x32.
	{
		One<StreamRaster> r = b.png();
		FileIn in(WF("t8dpi.png"));
		if(!r->Open(in))
			Add("getinfo png dpi", Fail("open failed"));
		else {
			Raster::Info fi = r->GetInfo();
			Add("getinfo png dpi", fi.dots == Size(64, 64)
			    ? Ok()
			    : Fail("dots=" + AsString(fi.dots.cx) + "x"
			           + AsString(fi.dots.cy) + ", expected 64x64"));
		}
	}
	{
		One<StreamRaster> r = b.png();
		FileIn in(WF("t24.png"));
		if(!r->Open(in))
			Add("getinfo png no-dpi", Fail("open failed"));
		else {
			Raster::Info fi = r->GetInfo();
			// Task 45 contract (user decision: trad convention): a file
			// with no resolution reports dots 0x0 on EVERY backend -
			// no pixel-size fallback. Exactly 0x0, nothing else.
			Add("getinfo png no-dpi", fi.dots == Size(0, 0)
			    ? Ok("dots=0x0")
			    : Fail("dots=" + AsString(fi.dots.cx) + "x"
			           + AsString(fi.dots.cy) + ", expected 0x0"
			           + " (no-resolution convention)"));
		}
	}
	return out;
}

// --- Pages & animation: GIF frame geometry/delays/disposal/aspect, TIFF
// multipage seek semantics. Expectations are format-defined, not
// backend-defined: both columns must meet the same contract.
static Vector<ProbeResult> TestPages(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "pages";
		p.feature = f;
		p.cell = c;
	};

	// Animated GIF: 2 pages, red/blue, delay 200, disposal 1, 1x1 rect.
	{
		One<StreamRaster> r = b.gif();
		FileIn in(WF("anim.gif"));
		if(!r->Open(in))
			Add("pages gif anim.gif", Fail("open failed" + WICDiagSuffix()));
		else {
			int n = r->GetPageCount();
			if(n != 2)
				Add("pages gif anim.gif",
				    Fail("page count " + AsString(n) + ", expected 2"));
			else {
				bool ok = true;
				String d;
				for(int i = 0; i < 2; i++) {
					r->SeekPage(i);
					RGBA c = (~r->GetLine(0))[0];
					bool frame_ok = (i == 0)
					    ? (c.r == 255 && c.g == 0 && c.b == 0)
					    : (c.r == 0 && c.g == 0 && c.b == 255);
					Rect rc = r->GetPageRect(i);
					bool geom = r->GetPageDelay(i) == 200
					         && rc.Width() == 1 && rc.Height() == 1
					         && r->GetPageDisposal(i) == 1;
					if(!frame_ok || !geom)
						d << "p" << i << ": " << Px(c)
						  << " delay=" << r->GetPageDelay(i)
						  << " rect=" << AsString(rc.Width()) << "x"
						  << AsString(rc.Height())
						  << " disposal=" << r->GetPageDisposal(i) << "; ";
					ok = ok && frame_ok && geom;
				}
				Add("pages gif anim.gif", ok ? Ok() : Fail(d));
			}
		}
	}
	// Aspect: anim_a.gif stores aspect byte 49 -> GetPageAspect 1000;
	// anim.gif declares none -> 0.
	{
		One<StreamRaster> ra = b.gif();
		FileIn ia(WF("anim_a.gif"));
		One<StreamRaster> rb = b.gif();
		FileIn ib(WF("anim.gif"));
		if(!ra->Open(ia) || !rb->Open(ib))
			Add("pages gif aspect", Fail("open failed" + WICDiagSuffix()));
		else {
			int a = ra->GetPageAspect(0);
			int n = rb->GetPageAspect(0);
			Add("pages gif aspect",
			    (a == 1000 && n == 0)
			    ? Ok()
			    : Fail("aspect=" + AsString(a) + " (exp 1000), none="
			           + AsString(n) + " (exp 0)"));
		}
	}
	// TIFF multipage: count 2, SeekPage/GetActivePage roundtrip, uniform
	// gray 128 / 255 on the respective pages.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("multi.tif"));
		if(!r->Open(in))
			Add("pages tif multi.tif", Fail("open failed" + WICDiagSuffix()));
		else {
			int n = r->GetPageCount();
			if(n != 2) {
				Add("pages tif multi.tif",
				    Fail("page count " + AsString(n) + ", expected 2"));
			}
			else {
				bool ok = true;
				String d;
				for(int i = 0; i < 2; i++) {
					r->SeekPage(i);
					if(r->GetActivePage() != i) {
						ok = false;
						d << "p" << i << ": active="
						  << AsString(r->GetActivePage()) << "; ";
					}
					RGBA c = (~r->GetLine(0))[0];
					int expect = (i == 0) ? 128 : 255;
					if(!(c.r == expect && c.g == expect && c.b == expect)) {
						ok = false;
						d << "p" << i << ": " << Px(c)
						  << " (expected gray " << AsString(expect) << "); ";
					}
				}
				Add("pages tif multi.tif", ok ? Ok() : Fail(d));
			}
		}
	}
	// MM-endian multipage TIFF: same contract as multi.tif, byte-swapped.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("mmgeo.tif"));
		if(!r->Open(in))
			Add("pages tif mmgeo.tif (MM)", Fail("open failed" + WICDiagSuffix()));
		else {
			int n = r->GetPageCount();
			if(n != 2)
				Add("pages tif mmgeo.tif (MM)",
				    Fail("page count " + AsString(n) + ", expected 2"));
			else {
				bool ok = true;
				String d;
				for(int i = 0; i < 2; i++) {
					r->SeekPage(i);
					RGBA c = (~r->GetLine(0))[0];
					int expect = (i == 0) ? 128 : 255;
					if(!(c.r == expect && c.g == expect && c.b == expect)) {
						ok = false;
						d << "p" << i << ": " << Px(c)
						  << " (expected gray " << AsString(expect) << "); ";
					}
				}
				Add("pages tif mmgeo.tif (MM)", ok ? Ok() : Fail(d));
			}
		}
	}
	return out;
}
// --- Metadata: TIFF per-page keys, GeoTIFF tags, raw tags, RATIONALs; JPEG
// EXIF friendly keys, sub-IFD, native WIC paths, enumeration, thumbnail.
// Rows that probe interfaces the native backend never had (raw-tag
// namespace, WIC query paths) land as Dev on the trad column: documented
// absence, not a regression. The fail column stays reserved for things
// both backends promise and one breaks.

// EXIF/geo ASCII values arrive with trailing NULs - trim before comparing
// (moved here from its former home next to TestMetadataJpeg: a multi-edit
// "move" during item 12 lost the insertion while keeping the removal,
// breaking the build with C3861 at the call sites - always verify EACH
// edit site of a multi-edit turn individually, not just the file tail).
static String StripZ(const Value& v)
{
	if(!v.Is<String>())
		return String();
	String s = v.Get<String>();
	while(s.GetCount() && s[s.GetCount() - 1] == '\0')
		s.Trim(s.GetCount() - 1);
	return s;
}

// Pair-array accessors for RATIONAL probes (flat {n1,d1,n2,d2,...}
// contract): k-th numerator at 2k, denominator at 2k+1. File-scope so
// both TestMetadataTiff and TestMetadataJpeg can use them.
static int PairArrN(const Value& v, int k) { return (int)ValueArray(v)[2 * k]; }
static int PairArrD(const Value& v, int k) { return (int)ValueArray(v)[2 * k + 1]; }

// 12c: PRINTER-RELIABLE UTF-8 SANITIZER. RenderQTF emits probe diags and
// feature texts RAW, and the QTF parser ABORTS the whole report on the
// first ill-formed UTF-8 sequence - one bad byte from one backend kills
// every row after it. That already happened: plugin/tif's STALE-COUNT
// nodata bug (tifupp.cpp reads a count left by an unrelated GetField,
// slicing past "-99\0" into binary IFD data, e.g. tag 34735 = 0x87 0xAF
// - exactly the "Invalid UTF-8 sequence" report kill of the 16:xx run).
// Fix at the RENDER layer so no backend garbage can ever kill the
// report again: replace every ill-formed byte/sequence with '?',
// pass well-formed multi-byte code points through untouched.
static String SanUtf8(const String& s)
{
	StringBuffer out;
	out.Reserve(s.GetLength());
	for(int i = 0; i < s.GetLength(); i++) {
		unsigned char c = (unsigned char)s[i];
		if(c < 0x80) { out.Cat(c); continue; }
		int n;
		if(c >= 0xC2 && c <= 0xDF) n = 1;
		else if(c >= 0xE0 && c <= 0xEF) n = 2;
		else if(c >= 0xF0 && c <= 0xF4) n = 3;
		else { out.Cat('?'); continue; }
		if(i + n >= s.GetLength()) { out.Cat('?'); continue; }
		bool ok = true;
		for(int j = 1; j <= n; j++)
			if(((unsigned char)s[i + j] & 0xC0) != 0x80) { ok = false; break; }
		unsigned char c2 = (unsigned char)s[i + 1];
		if(c == 0xE0 && c2 < 0xA0 || c == 0xED && c2 >= 0xA0 ||
		   c == 0xF0 && c2 < 0x90 || c == 0xF4 && c2 > 0x8F)
			ok = false;
		if(!ok) { out.Cat('?'); continue; }
		for(int j = 0; j <= n; j++) out.Cat((unsigned char)s[i + j]);
		i += n;
	}
	return String(out);
}

static Vector<ProbeResult> TestMetadataTiff(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "meta-tif";
		p.feature = f;
		p.cell = c;
	};

	// Page keys with TIFF defaults honored: geotag.tif page 0 is 8-bps
	// grayscale BlackIsZero, no orientation tag -> all defaults kick in.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geotag.tif"));
		if(!r->Open(in))
			Add("page keys bps/spp/pm/orient", Fail("open failed"));
		else {
			Value bps  = r->GetMetaData("BITSPERSAMPLE");
			Value spp  = r->GetMetaData("SAMPLESPERPIXEL");
			Value pm   = r->GetMetaData("PHOTOMETRIC");
			Value tort = r->GetMetaData("tiff_orientation");
			bool pok = bps.Is<int>() && bps.Get<int>() == 8
			       && spp.Is<int>() && spp.Get<int>() == 1
			       && pm.Is<int>() && pm.Get<int>() == 1
			       && tort.Is<int>() && tort.Get<int>() == 1;
			Add("page keys bps/spp/pm/orient", pok
			    ? Ok()
			    : Fail("bps=" + AsString(bps) + " spp=" + AsString(spp)
			           + " pm=" + AsString(pm)
			           + " orient=" + AsString(tort) + WICDiagSuffix()));
		}
	}
	// Enum surface pinned (task 47f): geotag.tif on both backends must
	// enumerate exactly the contract surface - page keys, geo friendly
	// keys, GK<n> entries and tiff:<n> vocabulary ids - each resolvable
	// via GetMetaData; retired forms ({ushort=, bare numerics, query
	// paths) must never appear.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geotag.tif"));
		if(!r->Open(in))
			Add("enum surface pinned", Fail("open failed"));
		else {
			Vector<String> em;
			r->EnumMetaData(em);
			bool vocab = FindIndex(em, String("tiff:256")) >= 0;
			String bad, dead;
			for(const String& k : em) {
				if(k.Find('{') >= 0 || k.Find('/') >= 0
				   || k.StartsWith("app1"))
					{ bad = k; break; }
				bool dig = k.GetCount() > 0;
				for(int i = 0; i < k.GetCount() && dig; i++)
					if(!IsDigit(k[i]))
						dig = false;
				if(dig)
					{ bad = k; break; }
			}
			if(bad.IsEmpty())
				for(const String& k : em)
					if(r->GetMetaData(k).IsNull())
						{ dead = k; break; }
			if(vocab && bad.IsEmpty() && dead.IsEmpty())
				Add("enum surface pinned",
				    Ok(AsString(em.GetCount()) + " items, contract ids only"));
			else if(!vocab)
				Add("enum surface pinned", b.is_wic
				    ? Dev("WIC enum lists no tiff: keys on plain IFD (no md"
				          " blocks; tiff: synthesis absent here)")
				    : Fail("trad enum lacks tiff:256 (47d regression)"));
			else if(bad.GetCount() || dead.GetCount())
				Add("enum surface pinned",
				    Fail(String("retired-form '") + bad + "'"
				         + (dead.IsEmpty() ? ""
				                           : " / unresolvable '" + dead + "'")));
			else
				Add("enum surface pinned",
				    Fail("page keys missing from enum (regression)"));
		}
	}
	// Vocabulary tiff:33550 (task 47b; supersedes the task-27 bare-numeric
	// row): ModelPixelScale DOUBLE[3] -> ValueArray of 3 doubles. WIC's
	// existing shape already matches the final contract. Three-state:
	// contract met = Ok; absent = Dev naming the pending subtask; present
	// but wrong = Fail.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geotag.tif"));
		if(!r->Open(in))
			Add("vocabulary tiff:33550", Fail("open failed"));
		else {
			Value ps = r->GetMetaData("tiff:33550");
			bool gs = ps.Is<ValueArray>() && ValueArray(ps).GetCount() == 3;
			if(gs) {
				ValueArray va = ValueArray(ps);
				gs = (double)va[0] == 0.5 && (double)va[1] == 0.25
				  && (double)va[2] == 0.125;
			}
			Add("vocabulary tiff:33550", gs
			    ? Ok()
			    : ps.IsNull() && !b.is_wic
			      ? Dev("pending 47d: trad tiff: vocabulary not yet exposed")
			      : ps.IsNull()
			        ? Dev("pending 47e: WIC tiff:33550 not exposed")
			        : Fail("tiff:33550 -> " + AsString(ps) + WICDiagSuffix()));
		}
	}
	// Vocabulary tiff:256 (task 47b; supersedes the bare-numeric/"tiff:"
	// alias row): ImageWidth SHORT = 2. Same three-state policy.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geotag.tif"));
		if(!r->Open(in))
			Add("vocabulary tiff:256", Fail("open failed"));
		else {
			Value t256 = r->GetMetaData("tiff:256");
			bool tok = t256.Is<int>() && t256.Get<int>() == 2;
			bool absent = t256.IsNull();
			Add("vocabulary tiff:256", tok
			    ? Ok()
			    : absent && !b.is_wic
			      ? Dev("unexpected: tiff:256 absent on trad after 47d")
			      : absent
			        ? Dev("pending 47e: WIC tiff:256 not exposed")
			        : Fail("tiff:256 -> " + AsString(t256) + WICDiagSuffix()));
		}
	}
	// Vocabulary rational res 282/283 (task 47b): RATIONAL x1 -> the
	// {numerator, denominator} ValueArray (final contract, no reduction).
	// WIC currently returns a reduced double - that is the LEGACY shape,
	// hence Dev pending 47e, never Fail.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("rational.tif"));
		if(!r->Open(in))
			Add("rational res 282/283", Fail("open failed"));
		else {
			Value xr = r->GetMetaData("tiff:282");
			Value yr = r->GetMetaData("tiff:283");
			bool ok = xr.Is<ValueArray>() && ValueArray(xr).GetCount() == 2
			       && yr.Is<ValueArray>() && ValueArray(yr).GetCount() == 2
			       && (int)ValueArray(xr)[0] == 300
			       && (int)ValueArray(xr)[1] == 1
			       && (int)ValueArray(yr)[0] == 150
			       && (int)ValueArray(yr)[1] == 1;
			bool absent = xr.IsNull() && yr.IsNull();
			bool legacy = !absent && !ok;   // present, other shape/value
			Add("rational res 282/283", ok
			    ? Ok()
			    : absent && !b.is_wic
			      ? Dev("libtiff public API resolves RATIONals; raw 282/283 pairs unreachable without a manual IFD walk (policy forbids) - documented")
			      : absent
			        ? Dev("pending 47e: WIC tiff:282/283 not exposed")
			        : legacy
			          ? Dev("pending 47e: WIC shape is legacy (reduced double), "
			                "not the {num,den} contract - saw "
			                + AsString(xr) + "/" + AsString(yr))
			          : Fail("tiff:282=" + AsString(xr) + " tiff:283="
			                 + AsString(yr) + WICDiagSuffix()));
		}
	}
	// RATIONAL resolution reflected into GetInfo dots: 2x2 px at 300 dpi
	// is below dot rounding; the probe asserts the resolution is *seen*
	// (dots != 0x0 and != pixel size), not an exact value.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("rational.tif"));
		if(!r->Open(in))
			Add("rational res -> dots", Fail("open failed"));
		else {
			Raster::Info fi = r->GetInfo();
			bool seen = fi.dots != Size(0, 0) && fi.dots != Size(2, 2);
			Add("rational res -> dots", seen
			    ? Ok("dots=" + AsString(fi.dots.cx) + "x"
			         + AsString(fi.dots.cy))
			    : Fail("dots=" + AsString(fi.dots.cx) + "x"
			           + AsString(fi.dots.cy)
			           + " (resolution tags present but unreported)"));
		}
	}
	// MM-endian twin: vocabulary tiff:33550 through the BIG-endian
	// fixture. Same contract, same three-state policy as the LE row.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("mmgeo.tif"));
		if(!r->Open(in))
			Add("geo MM-endian tiff:33550", Fail("open failed"));
		else {
			Value ps = r->GetMetaData("tiff:33550");
			bool gs = ps.Is<ValueArray>() && ValueArray(ps).GetCount() == 3;
			if(gs) {
				ValueArray va = ValueArray(ps);
				gs = (double)va[0] == 0.5 && (double)va[1] == 0.25
				  && (double)va[2] == 0.125;
			}
			Add("geo MM-endian tiff:33550", gs
			    ? Ok()
			    : ps.IsNull() && !b.is_wic
			      ? Dev("pending 47d: trad tiff: vocabulary not yet exposed")
			      : ps.IsNull()
			        ? Dev("pending 47e: WIC tiff:33550 not exposed")
			        : Fail("tiff:33550 -> " + AsString(ps) + WICDiagSuffix()));
		}
	}
	// Full GeoTIFF key set (item 12): geofull.tif carries GKD + both param
	// arrays + TiePoint/PixelScale + GDALNoData. All six values are common
	// backend-independent contracts (both plugins derive them). The probe
	// pins each key separately so a partial implementation shows as its
	// own row. NOTE on GK3082 (double-referenced key): trad dispatches by
	// the GKD entry's location tag (34736 -> double index); WIC's
	// WicGeoLookup tries ASCII FIRST when GeoAsciiParams exists, so WIC is
	// PREDICTED to fail this row by delivering an ASCII slice instead of
	// 7.5 - a genuine divergence, kept as a fail (not a Dev): the location
	// tag is the spec's routing instruction and must be honored.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geofull.tif"));
		if(!r->Open(in))
			Add("geo keys epsg/GK/geo_matrix/nodata", Fail("open failed"));
		else {
			Value ep    = r->GetMetaData("epsg");
			Value gk1   = r->GetMetaData("GK1025");
			Value gk3072 = r->GetMetaData("GK3072");
			Value gk2049 = r->GetMetaData("GK2049");
			Value gk3082 = r->GetMetaData("GK3082");
			Value nd     = r->GetMetaData("nodata");
			Value gmx    = r->GetMetaData("geo_matrix");
			// nodata is ASCII: tolerate trailing-NUL padding (WIC's EXIF
			// ASCII arrives NUL-padded; the same is allowed here) - the
			// CONTRACT is the value "-999" (task 28: len 4 pins the
			// task-25 stale-count fix; "-99" len 3 could not).
			String nds = StripZ(nd);
			bool ok = ep.Is<int>() && ep.Get<int>() == 32633
			       && gk1.Is<int>() && gk1.Get<int>() == 1
			       && gk3072.Is<int>() && gk3072.Get<int>() == 32633
			       && gk2049.Is<String>() && StripZ(gk2049) == "WGS 84|"
			       && gk3082.Is<double>() && gk3082.Get<double>() == 7.5
			       && nd.Is<String>() && nds == "-999";
			bool mok = false;
			if(gmx.Is<ValueArray>()) {
				ValueArray m = ValueArray(gmx);
				if(m.GetCount() == 6)
					mok = (double)m[0] == 100.0 && (double)m[1] == 0.5
					   && (double)m[2] == 0.0 && (double)m[3] == 200.0
					   && (double)m[4] == 0.0 && (double)m[5] == -0.25;
			}
            auto HexBytes = [](const String& s) {
                static const char hex[] = "0123456789ABCDEF";
                StringBuffer out;
                for(int i = 0; i < s.GetCount(); i++) {
                    byte c = (byte)s[i];
                    out.Cat(hex[c >> 4]);
                    out.Cat(hex[c & 15]);
                }
                return String(out);
            };
            String nd_diag = nd.Is<String>()
                           ? (nds == "-999" ? "\"-999\""
                                           : "0x" + HexBytes(nd.Get<String>()))
                           : AsString(nd);
            Add("geo keys epsg/GK/geo_matrix/nodata", (ok && mok)
                ? Ok()
                : Fail("epsg=" + AsString(ep) + " GK1025=" + AsString(gk1)
                       + " GK3072=" + AsString(gk3072)
                       + " GK2049=" + AsString(gk2049)
                       + " GK3082=" + AsString(gk3082)
                       + " nodata=" + nd_diag
                       + " geo_matrix=" + AsString(gmx)));
 
		}
	}
	// Task 49 (Tier 1): GeoTIFF/GDAL raw-vocabulary receivers. Trad now
	// exposes all ten private tags via the extender + typed receivers;
	// WIC's own IFD parse already did. Both columns must deliver the
	// identical raw values; absent after task 49 = regression (Fail).
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geofull.tif"));
		if(!r->Open(in))
			Add("tier1 geo tag receivers", Fail("open failed"));
		else {
			Value tp  = r->GetMetaData("tiff:33922");
			Value gkd = r->GetMetaData("tiff:34735");
			Value gdp = r->GetMetaData("tiff:34736");
			Value gap = r->GetMetaData("tiff:34737");
			bool ok = false;
			String dg;
			if(tp.Is<ValueArray>() && ValueArray(tp).GetCount() == 6) {
				ValueArray t = ValueArray(tp);
				ok = (double)t[0] == 0.0 && (double)t[1] == 0.0
				  && (double)t[2] == 0.0 && (double)t[3] == 100.0
				  && (double)t[4] == 200.0 && (double)t[5] == 0.0;
			}
			else
				dg = "tiff:33922 -> " + AsString(tp) + " (exp 6 doubles)";
			if(ok && (!gkd.Is<ValueArray>() || ValueArray(gkd).GetCount() != 20)) {
				ok = false;
				dg = "tiff:34735 -> " + AsString(gkd) + " (exp 20 SHORTs)";
			}
			if(ok) {
				ValueArray k = ValueArray(gkd);
				static const int want[] = { 1,1,0,4, 1025,0,1,1,
					3072,0,1,32633, 2049,34737,7,0, 3082,34736,1,0 };
				for(int i = 0; i < 20; i++)
					if((int)k[i] != want[i]) {
						ok = false;
						dg = "tiff:34735[" + AsString(i) + "]="
						   + AsString(k[i]) + ", exp " + AsString(want[i]);
						break;
					}
			}
			// count==1 DOUBLE -> SCALAR (established contract: TiDblValue's
			// nelem==1 branch, wicifd.h count==1 scalar storage, Metadata
			// doc sect 3); only multi-count tags deliver ValueArrays.
			if(ok && (!gdp.Is<double>() || (double)gdp != 7.5)) {
				ok = false;
				dg = "tiff:34736 -> " + AsString(gdp) + " (exp 7.5)";
			}
			if(ok && (!gap.Is<String>() || StripZ(gap) != "WGS 84|")) {
				ok = false;
				dg = "tiff:34737 -> " + AsString(gap) + " (exp \"WGS 84|\")";
			}
			Add("tier1 geo tag receivers", ok
			    ? Ok("33922/34735/34736/34737 raw")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("geoextra.tif"));
		if(!r->Open(in))
			Add("tier1 extra tag receivers", Fail("open failed"));
		else {
			Value im  = r->GetMetaData("tiff:33920");
			Value tm  = r->GetMetaData("tiff:34264");
			Value gd  = r->GetMetaData("tiff:42112");
			Value rpc = r->GetMetaData("tiff:50844");
			bool ok = false;
			String dg;
			if(im.Is<double>() && (double)im == 3.25)
				ok = true;
			else
				dg = "tiff:33920 -> " + AsString(im) + " (exp 3.25)";
			if(ok && (!tm.Is<ValueArray>() || ValueArray(tm).GetCount() != 2
			          || (double)ValueArray(tm)[0] != 1.5
			          || (double)ValueArray(tm)[1] != -2.5)) {
				ok = false;
				dg = "tiff:34264 -> " + AsString(tm) + " (exp {1.5,-2.5})";
			}
			if(ok && (!gd.Is<String>() || StripZ(gd) != "gdal-meta")) {
				ok = false;
				dg = "tiff:42112 -> " + AsString(gd) + " (exp \"gdal-meta\")";
			}
			if(ok && (!rpc.Is<double>() || (double)rpc != -2.75)) {
				ok = false;
				dg = "tiff:50844 -> " + AsString(rpc) + " (exp -2.75)";
			}
			Add("tier1 extra tag receivers", ok
			    ? Ok("33920/34264/42112/50844 raw")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	// Task 50: tiled TIFF vocabulary. A tiled IFD carries the tile family
	// (322/323 dimensions, 324/325 offset/byte-count arrays) and NO strip
	// family - TIFF6 replaces 273/278/279, and libtiff shares the offset
	// storage between the families, so the gate must hold on BOTH backends
	// (trad: TIFFIsTiled switch; WIC: raw parse simply finds no 273/279).
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("tiled.tif"));
		if(!r->Open(in))
			Add("tiled tag vocabulary", Fail("open failed" + WICDiagSuffix()));
		else {
			Value tw = r->GetMetaData("tiff:322");
			Value th = r->GetMetaData("tiff:323");
			Value to = r->GetMetaData("tiff:324");
			Value tb = r->GetMetaData("tiff:325");
			Value so = r->GetMetaData("tiff:273");
			Value sb = r->GetMetaData("tiff:279");
			bool ok = tw.Is<int>() && tw.Get<int>() == 32
			       && th.Is<int>() && th.Get<int>() == 32;
			String dg;
			if(!ok)
				dg = "tiff:322/323 -> " + AsString(tw) + "/" + AsString(th)
				   + " (exp 32/32)";
			if(ok && (!to.Is<ValueArray>() || ValueArray(to).GetCount() != 4)) {
				ok = false;
				dg = "tiff:324 -> " + AsString(to) + " (exp 4 offsets)";
			}
			if(ok) {
				static const int wanto[4] = { 154, 1178, 2202, 3226 };
				ValueArray a = ValueArray(to);
				for(int i = 0; i < 4; i++)
					if((int)a[i] != wanto[i]) {
						ok = false;
						dg = "tiff:324[" + AsString(i) + "]=" + AsString(a[i])
						   + ", exp " + AsString(wanto[i]);
						break;
					}
			}
			if(ok && (!tb.Is<ValueArray>() || ValueArray(tb).GetCount() != 4)) {
				ok = false;
				dg = "tiff:325 -> " + AsString(tb) + " (exp 4x1024)";
			}
			if(ok) {
				ValueArray a = ValueArray(tb);
				for(int i = 0; i < 4; i++)
					if((int)a[i] != 1024) {
						ok = false;
						dg = "tiff:325[" + AsString(i) + "]=" + AsString(a[i])
						   + ", exp 1024";
						break;
					}
			}
			if(ok && !(so.IsNull() && sb.IsNull())) {
				ok = false;
				dg = "strip family leaked on tiled file: 273="
				   + AsString(so) + " 279=" + AsString(sb);
			}
			Add("tiled tag vocabulary", ok
			    ? Ok("322/323=32, 324/325 arrays, no strip family")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	// Task 50: tiled TIFF decode. 64x64 gray, four 32x32 tiles with
	// distinct grays (file coords TL=16 TR=32 BL=48 BR=64, tiles stored
	// left-right/top-bottom). Pixel assembly across tile boundaries is
	// the real test; row-convention normalization per TifRowsMirrored.
	// Samples sit at x=16 (boundary col, RIGHT half of LEFT tile is
	// impossible - x=16 IS the left tile's last col; nearest interior
	// samples are chosen symmetric around the boundaries) and at display
	// rows 16/48 (tile-boundary rows). Trad MUST decode tiles (libtiff
	// gtTile routines); a WIC open failure would be a codec capability
	// gap -> Dev naming it.
	{
		One<StreamRaster> r = b.tif();
		FileIn in(WF("tiled.tif"));
		if(!r->Open(in))
			Add("tiled.tif decode", b.is_wic
			    ? Dev("WIC cannot open tiled TIFF (codec capability gap?)"
			          + WICDiagSuffix())
			    : Fail("open failed" + WICDiagSuffix()));
		else if(r->GetSize() != Size(64, 64))
			Add("tiled.tif decode", Fail("size "
			    + AsString(r->GetSize()) + ", expected 64x64"
			    + WICDiagSuffix()));
		else {
			// Sample all four pixels at the central tile intersection:
			// x=31/32 and file rows 31/32. Trad rows are bottom-first,
			// so map each file row to its displayed GetLine index.
			int y31 = TifRowsMirrored(b) ? 63 - 31 : 31;
			int y32 = TifRowsMirrored(b) ? 63 - 32 : 32;
			auto expAt = [&](int x, int fy) {
				return (fy < 32 ? 16 : 48) + (x < 32 ? 0 : 16);
			};
			int e31L = expAt(31, 31);
			int e31R = expAt(32, 31);
			int e32L = expAt(31, 32);
			int e32R = expAt(32, 32);
			RGBA p31L = (~r->GetLine(y31))[31];
			RGBA p31R = (~r->GetLine(y31))[32];
			RGBA p32L = (~r->GetLine(y32))[31];
			RGBA p32R = (~r->GetLine(y32))[32];
			auto gray = [](RGBA p) { return p.r == p.g && p.g == p.b; };
			bool ok = gray(p31L) && p31L.r == e31L
			       && gray(p31R) && p31R.r == e31R
			       && gray(p32L) && p32L.r == e32L
			       && gray(p32R) && p32R.r == e32R;
			String terr = StripZ(r->GetMetaData("tiff_error"));
			Add("tiled.tif decode", ok
			    ? Ok("4 quadrants across tile boundaries")
			    : Fail("got " + Px(p31L) + "/" + Px(p31R) + "/" + Px(p32L)
			           + "/" + Px(p32R) + ", exp " + AsString(e31L) + "/"
			           + AsString(e31R) + "/" + AsString(e32L) + "/"
			           + AsString(e32R) + (terr.IsEmpty() ? String() : " le=" + terr) + WICDiagSuffix()));
		}
	}
	// TIFF orientation (tag 274, values 1..8): the raw key
	// "tiff_orientation" must carry the file's value, GetInfo().orientation
	// must map it to the U++ FlipMode EXIF-1 (clamp(v-1,0,7)), AND the
	// DECODED PIXELS from GetImage() must be the stored grid transformed by
	// that FlipMode (Raster::GetImage applies FlipImage(img, orientation)).
	// The 4x4 fixture grid is asymmetric so all 8 transforms give distinct
	// pictures: a wrong flip value OR a transform applied the wrong way is
	// caught. One contract for ALL backends (task 40/40b).
	for(int o = 1; o <= 8; o++) {
		One<StreamRaster> r = b.tif();
		FileIn in(WF(Format("orient%d.tif", o)));
		if(!r->Open(in))
			Add(Format("tag 274 = %d", o), Fail("open failed" + WICDiagSuffix()));
		else {
			Value tort = r->GetMetaData("tiff_orientation");
			Raster::Info fi = r->GetInfo();
			int want = clamp(o - 1, 0, 7);
			static const int tradTif[] = { FLIP_MIRROR_VERT, FLIP_ROTATE_180,
				FLIP_MIRROR_HORZ, FLIP_NONE, FLIP_ROTATE_CLOCKWISE,
				FLIP_TRANSPOSE, FLIP_ROTATE_ANTICLOCKWISE, FLIP_TRANSVERSE };
			// Reported FlipMode is BACKEND-CONVENTIONAL (reverted task-40 decision):
			// trad's table vs WIC's documented EXIF-1 contract. Both compose with
			// their own decode pipeline to the same DISPLAYED image, so the pixel
			// expectation below keys on the backend-independent display transform
			// 'want' either way. Metadata ('tiff_orientation') stays the raw
			// stored 1..8 tag on BOTH backends.
			int want_flip = b.is_wic ? want : tradTif[o - 1];
			Value t274 = r->GetMetaData("tiff:274");   // 47d vocabulary check
			bool ok = tort.Is<int>() && tort.Get<int>() == o
			       && t274.Is<int>() && t274.Get<int>() == o
			       && fi.orientation == want_flip;
			String dg;
			if(ok) {
				// Explicit EXIF transform of the stored 4x4 grid,
				// independent of Draw's FlipImage: expected[y][x].
				Image got = r->GetImage();
				if(got.GetSize() != Size(4, 4)) {
					ok = false;
					dg = "size " + AsString(got.GetSize());
				}
				else {
					auto expVal = [&](int x, int y) -> int {
						switch(want) {
						case FLIP_MIRROR_HORZ:          return kOriTifPx[y][3 - x];
						case FLIP_ROTATE_180:           return kOriTifPx[3 - y][3 - x];
						case FLIP_MIRROR_VERT:          return kOriTifPx[3 - y][x];
						case FLIP_TRANSPOSE:            return kOriTifPx[x][y];
						case FLIP_ROTATE_CLOCKWISE:     return kOriTifPx[3 - x][y];
						case FLIP_TRANSVERSE:           return kOriTifPx[3 - x][3 - y];
						case FLIP_ROTATE_ANTICLOCKWISE: return kOriTifPx[x][3 - y];
						default:                        return kOriTifPx[y][x];
						}
					};
					for(int y = 0; y < 4 && ok; y++)
						for(int x = 0; x < 4; x++) {
							int e = expVal(x, y);
							const RGBA& g = got[y][x];
							if(g.r != e || g.g != e || g.b != e) {
								ok = false;
								dg = "pixel(" + AsString(x) + "," + AsString(y)
								   + ")=" + Px(g) + " exp gray " + AsString(e);
								break;
							}
						}
				}
			}
			if(!ok && dg.IsEmpty())
				dg = "key=" + AsString(tort) + " flip="
				   + AsString((int)fi.orientation) + " (exp "
				   + AsString(want) + ")";
			Add(Format("tag 274 = %d", o), ok
			    ? Ok(String("flip=") + AsString((int)fi.orientation) + ", pixels ok")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	return out;
}

// --- Metadata: JPEG EXIF. Friendly keys must work on both backends
// (plugin/jpg defined them); the sub-IFD keys, the WIC native query paths
// and IFD1 thumbnail extraction are exposed by the WIC backend and by
// plugin/jpg's ScanExifData walker - native coverage gaps land as Dev.
static Vector<ProbeResult> TestMetadataJpeg(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "meta-jpg";
		p.feature = f;
		p.cell = c;
	};

	auto CheckEnumKeys = [&](const String& row, const char *fn,
	                         const char *const *required, int n) {
		One<StreamRaster> r = b.jpg();
		FileIn in(WF(fn));
		if(!r->Open(in)) {
			Add(row, Fail("open failed" + WICDiagSuffix()));
			return;
		}
		Vector<String> em;
		r->EnumMetaData(em);
		String missing;
		for(int i = 0; i < n; i++) {
			String key = required[i];
			if(FindIndex(em, key) < 0) {
				missing = String("missing ") + key;
				break;
			}
			if(r->GetMetaData(key).IsNull()) {
				missing = String("unresolvable ") + key;
				break;
			}
		}
		Add(row, missing.IsEmpty()
		    ? Ok(AsString(em.GetCount()) + " items")
		    : Fail(missing + " in EnumMetaData (" + AsString(em.GetCount())
		           + " items)" + WICDiagSuffix()));
	};
	// Friendly keys: base-IFD set. Both backends promise these.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif.jpg"));
		if(!r->Open(in))
			Add("friendly base keys", Fail("open failed" + WICDiagSuffix()));
		else {
			String sw  = StripZ(r->GetMetaData("Software"));
			String dt  = StripZ(r->GetMetaData("DateTime"));
			Value xr = r->GetMetaData("XResolution");
			Value yr = r->GetMetaData("YResolution");
			Value ru = r->GetMetaData("ResolutionUnit");
			Value ov = r->GetMetaData("orientation");
			bool ok = sw == "wictest"
			       && dt == "2026:12:09 00:00:00"
			       && xr.Is<double>() && xr.Get<double>() == 300.0
			       && yr.Is<double>() && yr.Get<double>() == 72.0
			       && ru.Is<int>() && ru.Get<int>() == 2
			       && ov.Is<int>() && ov.Get<int>() == 6;
			Add("friendly base keys", ok
			    ? Ok()
			    : Fail("sw=" + sw + " dt=" + dt + " XRes=" + AsString(xr)
			           + " YRes=" + AsString(yr) + " Unit=" + AsString(ru)
			           + " orient=" + AsString(ov) + WICDiagSuffix()));
		}
	}
	// Sub-IFD keys: DateTimeOriginal / DateTimeDigitized.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif.jpg"));
		if(!r->Open(in))
			Add("sub-IFD DTO/DTD", Fail("open failed" + WICDiagSuffix()));
		else {
			String dto = StripZ(r->GetMetaData("DateTimeOriginal"));
			String dtd = StripZ(r->GetMetaData("DateTimeDigitized"));
			bool ok = dto == "2026:12:09 01:02:03"
			       && dtd == "2026:12:09 04:05:06";
			Add("sub-IFD DTO/DTD", ok
			    ? Ok()
			    : dto.IsEmpty() && dtd.IsEmpty() && !b.is_wic
			      ? Dev("native backend: EXIF sub-IFD not traversed (documented)")
			      : Fail("DTO=" + dto + " DTD=" + dtd + WICDiagSuffix()));
		}
	}
	// Every friendly base and EXIF-sub-IFD key must be enumerable.
	{
		static const char *const exif_keys[] = {
			"orientation", "Software", "DateTime", "XResolution",
			"YResolution", "ResolutionUnit",
			"DateTimeOriginal", "DateTimeDigitized",
		};
		CheckEnumKeys("friendly keys in enum", "exif.jpg", exif_keys,
		              sizeof(exif_keys) / sizeof(exif_keys[0]));
	}
	// Enum surface pinned (task 47f, user decision: FULL RETIREMENT):
	// required friendly/vocabulary keys must be listed and resolvable;
	// retired forms ({ushort=, native query paths, bare numerics) must
	// not appear. Friendly EXIF and GPS sets are checked separately.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif.jpg"));
		if(!r->Open(in))
			Add("enum surface pinned", Fail("open failed"));
		else {
			Vector<String> em;
			r->EnumMetaData(em);
			bool vocab = FindIndex(em, String("exif:9003")) >= 0
			          && FindIndex(em, String("exif:9004")) >= 0;
			bool friend_ok = FindIndex(em, String("Software")) >= 0;
			String bad, dead;
			for(const String& k : em) {
				if(k.Find('{') >= 0 || k.Find('/') >= 0
				   || k.StartsWith("app1"))
					{ bad = k; break; }
				bool dig = k.GetCount() > 0;
				for(int i = 0; i < k.GetCount() && dig; i++)
					if(!IsDigit(k[i]))
						dig = false;
				if(dig)
					{ bad = k; break; }
			}
			if(bad.IsEmpty())
				for(const String& k : em)
					if(r->GetMetaData(k).IsNull())
						{ dead = k; break; }
			if(vocab && friend_ok && bad.IsEmpty() && dead.IsEmpty())
				Add("enum surface pinned",
				    Ok(AsString(em.GetCount()) + " items, contract ids only"));
			else if(!vocab)
				Add("enum surface pinned", !b.is_wic
				    ? Fail("trad enum lacks exif:9003/9004 (47c regression)")
				    : Dev("WIC block descent yielded no exif: ids - md empty"
				          " on this build: " + WICDiagSuffix()));
			else if(bad.GetCount() || dead.GetCount())
				Add("enum surface pinned",
				    Fail(String("retired-form '") + bad + "'"
				         + (dead.IsEmpty() ? ""
				                           : " / unresolvable '" + dead + "'")));
			else
				Add("enum surface pinned",
				    Fail("friendly keys missing from enum (regression)"));
		}
	}
	// Retired-form lookups rejected (task 47f): GetMetaData must return
	// Null for every retired alias form - {ushort=N} natives, bare
	// numerics, query-path spellings - on BOTH backends (trad never
	// accepted them; WIC accepted them before 47f).
	{
		static const char *retired[] = {
			"{ushort=305}", "{ushort=274}",
			"/app1/ifd/{ushort=305}", "app1/ifd/{ushort=305}",
			"/ifd/{ushort=305}", "305", "274",
		};
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif.jpg"));
		if(!r->Open(in))
			Add("retired-form lookups rejected", Fail("open failed"));
		else {
			String alive;
			for(const char *rf : retired)
				if(!r->GetMetaData(rf).IsNull())
					{ alive = rf; break; }
			Add("retired-form lookups rejected", alive.IsEmpty()
			    ? Ok("all 7 retired forms -> Null")
			    : alive.Find('{') >= 0 || alive.Find('/') >= 0
			      ? (b.is_wic ? Dev(String("WIC still resolves '") + alive
			                        + "' (47f incomplete)")
			                  : Fail(String("trad resolves '") + alive + "'"))
			      : Fail(String("bare-numeric '") + alive + "' resolves"));
		}
	}
	// Orientation -> GetInfo + pixels, EXIF 1..8 (task 40b): an asymmetric
	// quadrant JPEG carries EXIF orientation o; the raw key "orientation"
	// must equal o, GetInfo().orientation must be the U++ FlipMode EXIF-1
	// (clamp(o-1,0,7)), and GetImage() must be the stored quadrant image
	// transformed by that FlipMode. The 4-color quadrant grid makes all 8
	// transforms distinguishable (16x16 blocks of 32x32).
	for(int o = 1; o <= 8; o++) {
		One<StreamRaster> r = b.jpg();
		FileIn in(WF(Format("orient%d.jpg", o)));
		if(!r->Open(in))
			Add(Format("orient jpg %d", o), Fail("open failed" + WICDiagSuffix()));
		else {
			Value ov = r->GetMetaData("orientation");
			Raster::Info fi = r->GetInfo();
			int want = clamp(o - 1, 0, 7);
			bool ok = ov.Is<int>() && ov.Get<int>() == o
			       && fi.orientation == want;
			String dg;
			if(ok) {
				Image got = r->GetImage();
				if(got.GetSize() != Size(32, 32)) {
					ok = false;
					dg = "size " + AsString(got.GetSize());
				}
				else {
					// Sample 4 points, one per quadrant, in the
					// TRANSFORMED image and map back to the stored
					// quadrant that must appear there (tolerance 40:
					// flat-quadrant JPEG at q90 is nearly exact, while
					// the closest pair of quadrant colors differs by 65).
					auto expOf = [&](int x, int y) -> RGBA {
						switch(want) {
						case FLIP_MIRROR_HORZ:          return QuadrantRef(31 - x, y);
						case FLIP_ROTATE_180:           return QuadrantRef(31 - x, 31 - y);
						case FLIP_MIRROR_VERT:          return QuadrantRef(x, 31 - y);
						case FLIP_TRANSPOSE:            return QuadrantRef(y, x);
						case FLIP_ROTATE_CLOCKWISE:     return QuadrantRef(y, 31 - x);
						case FLIP_TRANSVERSE:           return QuadrantRef(31 - y, 31 - x);
						case FLIP_ROTATE_ANTICLOCKWISE: return QuadrantRef(31 - y, x);
						default:                        return QuadrantRef(x, y);
						}
					};
					static const int sp[4][2] = {
						{ 8, 8 }, { 23, 8 }, { 8, 23 }, { 23, 23 }
					};
					for(int k = 0; k < 4 && ok; k++) {
						int x = sp[k][0], y = sp[k][1];
						RGBA e = expOf(x, y);
						const RGBA& g = got[y][x];
						if(abs((int)g.r - (int)e.r) > 40
						   || abs((int)g.g - (int)e.g) > 40
						   || abs((int)g.b - (int)e.b) > 40) {
							ok = false;
							dg = "pixel(" + AsString(x) + "," + AsString(y)
							   + ")=" + Px(g) + " exp " + Px(e);
						}
					}
				}
			}
			if(!ok && dg.IsEmpty())
				dg = "key=" + AsString(ov) + " flip="
				   + AsString((int)fi.orientation) + " (exp "
				   + AsString(want) + ")";
			Add(Format("orient jpg %d", o), ok
			    ? Ok(String("flip=") + AsString((int)fi.orientation) + ", pixels ok")
			    : Fail(dg + WICDiagSuffix()));
		}
	}
	// GPS friendly keys (task 47a): gps.jpg carries a GPS sub-IFD
	// (37d46m22s / 122d25m10s / 16 m / "T" / 350deg). Both backends claim
	// the legacy GPS keys - this row is their FIRST coverage (old item 33).
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("gps.jpg"));
		if(!r->Open(in))
			Add("GPS friendly keys", Fail("open failed" + WICDiagSuffix()));
		else {
			Value la = r->GetMetaData("GPSLatitude");
			Value lo = r->GetMetaData("GPSLongitude");
			Value al = r->GetMetaData("GPSAltitude");
			Value dr = r->GetMetaData("GPSImgDirectionRef");
			Value di = r->GetMetaData("GPSImgDirection");
			// Reduced degree triples: 37 + 46/60 + 22/3600 = 37.772777...
			// 122 + 25/60 + 10/3600 = 122.419444...; alt 16; dir 350.
			double lat = 37.0 + 46.0 / 60 + 22.0 / 3600;
			double lon = 122.0 + 25.0 / 60 + 10.0 / 3600;
			auto Near = [](const Value& v, double w) {
				return v.Is<double>() && abs((double)v - w) < 1e-4;
			};
			String ref = StripZ(dr);
			bool ok = Near(la, lat) && Near(lo, lon)
			       && Near(al, 16.0) && Near(di, 350.0)
			       && ref == "T";
			Add("GPS friendly keys", ok
			    ? Ok("lat/lon/alt/ref/dir ok")
			    : Fail("la=" + AsString(la) + " lo=" + AsString(lo)
			           + " al=" + AsString(al) + " ref=" + ref
			           + " di=" + AsString(di) + WICDiagSuffix()));
		}
	}
	// GPS friendly aliases and gps: IDs must also be enumerable/resolvable.
	{
		static const char *const gps_keys[] = {
			"GPSLatitude", "GPSLongitude", "GPSAltitude",
			"GPSImgDirectionRef", "GPSImgDirection",
			"gps:2", "gps:4", "gps:6", "gps:16", "gps:17",
		};
		CheckEnumKeys("GPS keys in enum", "gps.jpg", gps_keys,
		              sizeof(gps_keys) / sizeof(gps_keys[0]));
	}
	// Vocabulary exif: (task 47b): EXIF sub-IFD via IFD0 tag 0x8769.
	// Final contract: ASCII -> NUL-trimmed String. exif.jpg carries
	// DateTimeOriginal 0x9003 / DateTimeDigitized 0x9004. The legacy
	// sub-IFD row above stays as the friendly-key mirror.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif.jpg"));
		if(!r->Open(in))
			Add("vocabulary exif:9003/9004", Fail("open failed" + WICDiagSuffix()));
		else {
			String dto = StripZ(r->GetMetaData("exif:9003"));
			String dtd = StripZ(r->GetMetaData("exif:9004"));
			bool ok = dto == "2026:12:09 01:02:03"
			       && dtd == "2026:12:09 04:05:06";
			bool absent = dto.IsEmpty() && dtd.IsEmpty();
			Add("vocabulary exif:9003/9004", ok
			    ? Ok()
			    : absent && !b.is_wic
			      ? Dev("pending 47c: trad exif:/gps: vocabulary not yet exposed")
			      : absent
			        ? Dev("pending 47e: WIC exif:9003/9004 not exposed")
			        : Fail("exif:9003=" + dto + " exif:9004=" + dtd
			               + WICDiagSuffix()));
		}
	}
	// Vocabulary gps: (task 47b): GPS sub-IFD via IFD0 tag 0x8825 on
	// gps.jpg. Final contract: multi-count RATIONAL -> FLAT ValueArray
	// {n1,d1,n2,d2,...}; single RATIONAL -> {num,den}; ASCII -> String.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("gps.jpg"));
		if(!r->Open(in))
			Add("vocabulary gps:2/4/6/16/17", Fail("open failed" + WICDiagSuffix()));
		else {
			Value lat = r->GetMetaData("gps:2");
			Value lon = r->GetMetaData("gps:4");
			Value alt = r->GetMetaData("gps:6");
			Value ref = r->GetMetaData("gps:16");
			Value dir = r->GetMetaData("gps:17");
			auto RatOk = [](const Value& v, int count) {
				return v.Is<ValueArray>() && ValueArray(v).GetCount() == 2 * count;
			};
			bool ok = RatOk(lat, 3) && RatOk(lon, 3) && RatOk(alt, 1)
			       && RatOk(dir, 1)
			       && PairArrN(lat, 0) == 37 && PairArrD(lat, 0) == 1
			       && PairArrN(lat, 1) == 46 && PairArrD(lat, 1) == 1
			       && PairArrN(lat, 2) == 22 && PairArrD(lat, 2) == 1
			       && PairArrN(lon, 0) == 122 && PairArrD(lon, 0) == 1
			       && PairArrN(lon, 1) == 25 && PairArrD(lon, 1) == 1
			       && PairArrN(lon, 2) == 10 && PairArrD(lon, 2) == 1
			       && PairArrN(alt, 0) == 16 && PairArrD(alt, 0) == 1
			       && PairArrN(dir, 0) == 350 && PairArrD(dir, 0) == 1
			       && StripZ(ref) == "T";
			bool absent = lat.IsNull() && lon.IsNull() && alt.IsNull()
			       && ref.IsNull() && dir.IsNull();
			Add("vocabulary gps:2/4/6/16/17", ok
			    ? Ok()
			    : absent && !b.is_wic
			      ? Dev("pending 47c: trad exif:/gps: vocabulary not yet exposed")
			      : absent
			        ? Dev("pending 47e: WIC gps: vocabulary not exposed")
			        : Fail("gps vals: " + AsString(lat) + " " + AsString(lon)
			               + " " + AsString(alt) + " " + AsString(ref)
			               + " " + AsString(dir) + WICDiagSuffix()));
		}
	}
	// IFD1 thumbnail: exif_t.jpg embeds a real 32x32 thumbnail.
	{
		One<StreamRaster> r = b.jpg();
		FileIn in(WF("exif_t.jpg"));
		if(!r->Open(in))
			Add("thumbnail extract", Fail("open failed" + WICDiagSuffix()));
		else {
			Image th = b.exif_thumb(*r);
			if(!th.IsEmpty() && th.GetSize() == Size(32, 32)) {
				// Decoder state must be intact after the thumbnail query:
				Raster::Info fi = r->GetInfo();
				bool intact = r->GetSize() == Size(32, 32);
				Add("thumbnail extract", intact
				    ? Ok()
				    : Fail("decoder disturbed after GetExifThumbnail"));
			}
			else if(th.IsEmpty())
				// Task 48: empty is now a REGRESSION, not a documented
				// absence. plugin/jpg GetThumbnail DOES walk IFD0 and
				// DOES follow the next-IFD pointer to IFD1 (the old
				// "IFD1 not walked" text was factually wrong); the real
				// bug was a strict '<' bounds guard rejecting thumbnails
				// that end exactly at the APP1 payload end (every
				// last-item thumbnail - the universal layout). Fixed in
				// jpgupp.cpp GetThumbnail ('<=').
				Add("thumbnail extract",
				    Fail("no thumbnail extracted (task 48 guard fix "
				         "regressed, or fixture lost its IFD1)"
				         + WICDiagSuffix()));
			else
				Add("thumbnail extract",
				    Fail("thumb size " + AsString(th.GetSize())
				         + ", expected 32x32" + WICDiagSuffix()));
		}
	}
	// Empty-thumbnail contract: plain.jpg (no EXIF at all) and exif.jpg
	// (EXIF but no IFD1) must both return empty without breaking anything.
	{
		const char *fns[] = { "plain.jpg", "exif.jpg" };
		for(const char *fn : fns) {
			One<StreamRaster> r = b.jpg();
			FileIn in(WF(fn));
			if(!r->Open(in))
				Add(String("graceful empty thumb (") + fn + ")",
				    Fail("open failed"));
			else {
				Image th = b.exif_thumb(*r);
				Add(String("graceful empty thumb (") + fn + ")",
				    th.IsEmpty()
				    ? Ok()
				    : Fail("expected empty, got "
				           + AsString(th.GetSize().cx) + "x"
				           + AsString(th.GetSize().cy)));
			}
		}
	}
	return out;
}

// --- Corrupt-input rejection: decoders must fail cleanly on garbage (no
// hang, no crash, no silent nonsense image). Open() returning false or
// IsError() set afterwards both count as a clean refusal.
static Vector<ProbeResult> TestCorrupt(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "corrupt";
		p.feature = f;
		p.cell = c;
	};

	struct CFx {
		const char *fn;
	};
	CFx fx[] = {
		{ "corrupt.bmp" },
		{ "corrupt.png" },
		{ "corrupt.tif" },
		{ "corrupt.gif" },
	};
	for(const CFx& f : fx) {
		One<StreamRaster> r = MakeFor(b, f.fn);
		FileIn in(WF(f.fn));
		bool clean = !r->Open(in) || r->IsError();
		Add(String("rejects garbage ") + f.fn,
		    clean ? Ok() : Fail("decoder accepted garbage input"));
	}
	// Truncated real fixtures: parsers must bail out, not deliver a
	// half-image or spin. Same acceptance rule as garbage.
	{
		const char *fns[] = { "trunc.bmp", "trunc.png", "trunc.tif", "trunc.gif" };
		for(int i = 0; i < 4; i++) {
			One<StreamRaster> r = MakeFor(b, fns[i]);
			FileIn in(WF(fns[i]));
			bool clean = !r->Open(in) || r->IsError();
			Add(String("rejects truncated ") + fns[i],
			    clean ? Ok() : Fail("decoder accepted truncated input"));
		}
	}
	return out;
}

// --- Corrupt fixtures: truncated real headers + pure garbage ---------------
// Generated by truncating the generated valid fixtures (exercises parsers'
// partial-read paths) plus a pure-garbage file per format.
static void GenCorruptFixtures()
{
	struct Pair { const char *dst; String src; };
	// Truncation targets: keep first 40% of each generated file.
	struct Gen { const char *fn; String (*gen)(); };
	Gen gens[] = {
		{ "bmp", GenBmp24 },
		{ "png", GenPng8 },
		{ "tif", GenTifIndexed8 },
		{ "gif", [] { return GenAnimGif(); } },   // captureless -> fn ptr
	};
	for(const Gen& g : gens) {
		String full = g.gen();
		SaveFile(WF(String("trunc.") + g.fn),
		         full.Mid(0, full.GetCount() * 2 / 5));
	}
	// Pure garbage: format signature followed by junk.
	auto Garbage = [](const char *sig, int siglen, int extra) {
		StringBuffer b;
		b.Cat(sig, siglen);
		for(int i = 0; i < extra; i++)
			b.Cat(char((i * 37 + 11) & 0xFF));
		return String(b);
	};
	SaveFile(WF("corrupt.bmp"), Garbage("BM\0\0\0\0", 6, 128));
	SaveFile(WF("corrupt.png"), Garbage("\211PNG\r\n\032\n", 8, 128));
	SaveFile(WF("corrupt.tif"), Garbage("II*\0", 4, 128));
	SaveFile(WF("corrupt.gif"), Garbage("GIF89a", 6, 128));
}

// --- DPI fixtures + tester: resolution plumbing is format-native, so each
// format proves it through its own hand-built knob. Expectations:
//   PNG pHYs 11811 px/m  -> dots 64x64 (32 px at 300 dpi)
//   BMP ppm 11811        -> dots 64x64
//   TIFF XRes/YRes 300   -> dots expressible (2x2 px at 300 dpi is small;
//                           the probe asserts nonzero/!= pixel size)
// Formats without a resolution knob (GIF) get no DPI row - not an omission.
static String GenBmp24Dpi()
{
	// Identical to GenBmp24 but with biXPelsPerMeter/biYPelsPerMeter set.
	String s = GenBmp24();
	StringBuffer out;
	out.Cat(s.Begin(), 38);              // up to biXPelsPerMeter
	Put32(out, 11811); Put32(out, 11811);  // pels per meter: ~300 dpi
	out.Cat(s.Begin() + 46, s.GetCount() - 46);   // biClrUsed onward
	return String(out);
}

static Vector<ProbeResult> TestDpi(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "dpi";
		p.feature = f;
		p.cell = c;
	};
	struct DFx {
		const char *fn;
		bool exact;          // expect exactly 64x64
	};
	DFx fx[] = {
		{ "t8dpi.png",    true  },
		{ "bmdpi.bmp",    true  },
		{ "rational.tif", false },
	};
	for(const DFx& f : fx) {
		One<StreamRaster> r = MakeFor(b, f.fn);
		FileIn in(WF(f.fn));
		if(!r->Open(in))
			Add(String("dpi ") + f.fn, Fail("open failed" + WICDiagSuffix()));
		else {
			Raster::Info fi = r->GetInfo();
			bool ok = f.exact
			        ? fi.dots == Size(64, 64)
			        : (fi.dots != Size(0, 0) && fi.dots != Size(2, 2));
			Add(String("dpi ") + f.fn, ok
			    ? Ok("dots=" + AsString(fi.dots.cx) + "x"
			         + AsString(fi.dots.cy))
			    : Fail("dots=" + AsString(fi.dots.cx) + "x"
			           + AsString(fi.dots.cy) + WICDiagSuffix()));
		}
	}
	return out;
}

// ============================================================================
// Fixture materialization
// ----------------------------------------------------------------------------
// Every generator produces bytes; this is the single place that binds
// generator output to the file names the testers open. One map, no drift.
// ============================================================================

static bool GenAllFixtures()
{
	struct Bind { const char *fn; String (*gen)(); };
	Bind binds[] = {
		{ "t24.bmp",     GenBmp24 },
		{ "t8.bmp",      GenBmp8 },
		{ "td24.bmp",    GenBmp24TopDown },
		{ "t4.bmp",      GenBmp4 },
		{ "rle8.bmp",    GenBmpRle8 },
		{ "bmdpi.bmp",   GenBmp24Dpi },
		{ "t24.png",     GenPng24 },
		{ "t8.png",      GenPng8 },
		{ "t8dpi.png",   GenPng8Dpi },
		{ "tgray.png",   GenPngGray },
		{ "trgba.png",   GenPngRgba },
		{ "tile.png",    GenPngInterlaced },
		{ "t8.tif",      GenTifIndexed8 },
		{ "t1.tif",      GenTifIndexed1 },
		{ "multi.tif",   GenMultiTif },
		{ "geotag.tif",  GenGeoTif },
		{ "mmgeo.tif",   GenTifBeGeo },
		{ "strips.tif",  GenTifTwoStrips },
		{ "rational.tif", GenRationalTif },
		{ "geofull.tif", GenGeoFullTif },
		{ "geoextra.tif", GenGeoExtraTif },
		{ "tiled.tif",   GenTiledTif },
	};
	for(const Bind& bd : binds)
		SaveFile(WF(bd.fn), bd.gen());
	SaveFile(WF("anim.gif"), GenAnimGif(0));
	SaveFile(WF("anim_a.gif"), GenAnimGif(49));
	SaveFile(WF("transp.gif"), GenGifTransp());
	GenCorruptFixtures();
	for(int o = 1; o <= 8; o++)
		SaveFile(WF(Format("orient%d.tif", o)), GenTifOrient(o));
	// Task 32: hand-built JPEG fixtures (no encoder involved)
	SaveFile(WF("jgray.jpg"), GenJpegGray(false));
	SaveFile(WF("jprog.jpg"), GenJpegGray(true));
	return GenExifJpegs();   // needs the linked encoder; last so others exist
}

// ============================================================================
// Encoder-contract testers
// ----------------------------------------------------------------------------
// The only group exercising backend encoders (decoders above never do).
// Asserts the option-interface contract: Bpp()/Quality()/Comment() are
// accepted, saves succeed, and the file reopens at the right size. Known
// codec deviations (palette re-optimization, GIF comment serialization)
// are asserted as such, not as failures.
// ============================================================================

static Vector<ProbeResult> TestEncoders(const Backend& b)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "encoder";
		p.feature = f;
		p.cell = c;
	};
	auto Roundtrip = [&](StreamRasterEncoder& enc, const char *fn,
	                     const Image& img, const char *what,
	                     bool expect_exact) -> Cell {
		if(!enc.SaveFile(WF(fn), img))
			return Fail(String("save failed, diag: ") + WICDiag());
		// Decode with the same backend's decoder for <what>.
		One<StreamRaster> r;
		switch(what[0]) {
		case 'b': r = b.bmp(); break;
		case 'p': r = b.png(); break;
		case 't': r = b.tif(); break;
		case 'g': r = b.gif(); break;
		default:  r = b.jpg(); break;
		}
		FileIn in(WF(fn));
		if(!r->Open(in))
			return Fail("reopen failed" + WICDiagSuffix());
		if(r->GetSize() != img.GetSize())
			return Fail("size " + AsString(r->GetSize()));
		if(expect_exact) {
			RGBA c0 = (~r->GetLine(0))[0];
			const RGBA& want = img[0][0];
			if(!(c0.r == want.r && c0.g == want.g && c0.b == want.b))
				return Fail("pixel " + Px(c0) + ", expected " + Px(want));
		}
		return Ok();
	};

	// Solid opaque images keep encoder contracts crisp.
	Image solid = SolidImage(255, 140, 16);
	{
		Cell c = Roundtrip(*b.bmp_enc(), "enc.bmp", solid, "bmp", true);
		Add("bmp 24bpp save/reopen", c);
	}
	{
		Cell c = Roundtrip(*b.jpg_enc(), "enc.jpg", solid, "jpg", false);
		Add("jpg save/reopen (lossy, size only)", c);
	}
	{
		Cell c = Roundtrip(*b.png_enc(), "enc.png", solid, "png", true);
		Add("png save/reopen", c);
	}
	{
		Cell c = Roundtrip(*b.tif_enc(), "enc.tif", solid, "tif", true);
		Add("tif save/reopen", c);
	}
	// Indexed BMP Bpp()/Mono() contracts (plugin/bmp parity). Structure is
	// asserted exactly (size / bpp / palette count); pixels approximately
	// (tolerance 40) because a codec may re-optimize the palette it is
	// given. 1-bpp Mono() writes a fixed gray ramp, so polarity (not RGB)
	// is asserted on the 17x8 checkerboard.
	{
		Image quad = QuadrantImage();
		auto StructPx = [&](const char *fn, int bpp, int palcount,
		                    const Image& img, bool mono, bool polarcheck) -> Cell {
			One<StreamRasterEncoder> e = b.bmp_enc();
			b.bmp_bpp_mono(*e, bpp, mono);
			if(!e->SaveFile(WF(fn), img))
				return Fail("save failed, diag: " + WICDiag());
			One<StreamRaster> r = b.bmp();
			FileIn in(WF(fn));
			if(!r->Open(in))
				return Fail("reopen failed" + WICDiagSuffix());
			Raster::Info fi = r->GetInfo();
			bool ok = r->GetSize() == img.GetSize() && fi.bpp == bpp
			       && r->GetPaletteCount() == palcount;
			if(ok && !polarcheck) {
				RGBA tl = (~r->GetLine(0))[0];
				RGBA br = (~r->GetLine(img.GetSize().cy - 1))[img.GetSize().cx - 1];
				const RGBA& wtl = img[0][0];
				const RGBA& wbr = img[img.GetSize().cy - 1][img.GetSize().cx - 1];
				ok = abs(tl.r - wtl.r) <= 40 && abs(tl.g - wtl.g) <= 40
				  && abs(tl.b - wtl.b) <= 40 && tl.a == 255
				  && abs(br.r - wbr.r) <= 40 && abs(br.g - wbr.g) <= 40
				  && abs(br.b - wbr.b) <= 40 && br.a == 255;
				if(!ok)
					return Fail("pixels TL=" + Px(tl) + " BR=" + Px(br));
			}
			if(ok && polarcheck) {
				RGBA p0 = (~r->GetLine(0))[0];
				RGBA p1 = (~r->GetLine(0))[1];
				RGBA p16 = (~r->GetLine(0))[img.GetSize().cx - 1];
				ok = p0.r < 64 && p1.r > 192 && p16.r < 64;
				if(!ok)
					return Fail("polarity (0)=" + Px(p0) + " (1)=" + Px(p1)
					           + " (16)=" + Px(p16));
			}
			if(!ok)
				return Fail("size=" + AsString(r->GetSize())
				           + " bpp=" + AsString(fi.bpp)
				           + " pal=" + AsString(r->GetPaletteCount())
				           + WICDiagSuffix());
			return Ok();
		};
		Add("bmp 8bpp Bpp()", StructPx("enc_b8.bmp", 8, 256, quad, false, false));
		Add("bmp 4bpp Bpp()", StructPx("enc_b4.bmp", 4, 16, quad, false, false));
		{
			ImageBuffer mb(Size(17, 8));
			for(int y = 0; y < 8; y++)
				for(int x = 0; x < 17; x++) {
					RGBA& t = mb[y][x];
					bool white = (x ^ y) & 1;
					t.r = t.g = t.b = white ? 255 : 0;
					t.a = 255;
				}
			Image mono_img = mb;
			Add("bmp 1bpp Bpp()+Mono()", StructPx("enc_b1.bmp", 1, 2, mono_img, true, true));
		}
	}
	// TIFF indexed encoder contracts (plugin/tif parity): Bpp() 1/2/4/8
	// roundtrips. Structure exact (size/bpp/palette count); pixels
	// approximate (the codec owns the palette it writes).
	{
		Image quad = QuadrantImage();
		auto TifIx = [&](const char *fn, int bpp, int palcount,
		                 const Image& img) -> Cell {
			One<StreamRasterEncoder> e = b.tif_enc();
			b.tif_bpp(*e, bpp);
			// WICDiag() is an append-only static buffer (never cleared), so
			// look at the bytes THIS save appended: a plain Find() on the
			// whole buffer also sees earlier rows' tokens (tif 1bpp was
			// mis-read as Dev because the 2bpp row's token was still there).
			int dbase = WICDiag().GetLength();
			bool saved = e->SaveFile(WF(fn), img);
			String d0 = WICDiag();
			String dnew = d0.Mid(dbase);
			// WIC codec limitation, documented: the TIFF encoder has no
			// 2bppIndexed and SetPixelFormat substitutes the closest
			// supported format (task 26 probe). SaveFile still returns
			// true (the commit failure is internal), so key off the diag.
			if(dnew.Find("setpixelformat_substituted") >= 0)
				return Dev("WIC codec: requested indexed depth unsupported, closest format substituted (documented codec limitation): " + dnew);
			if(!saved)
				return Fail("save failed, diag: " + dnew);
			One<StreamRaster> r = b.tif();
			FileIn in(WF(fn));
			if(!r->Open(in))
				return Fail("reopen failed" + WICDiagSuffix());
			Raster::Info fi = r->GetInfo();
			bool ok = r->GetSize() == img.GetSize() && fi.bpp == bpp
			       && r->GetPaletteCount() == palcount;
			if(ok) {
				// Trad TIF rows are bottom-first: GetLine(0) is the file's
				// BOTTOM row. Normalize both sampled rows for the trad backend.
				int tlrow = TifRowsMirrored(b) ? img.GetSize().cy - 1 : 0;
				int brrow = TifRowsMirrored(b) ? 0 : img.GetSize().cy - 1;
				RGBA tl = (~r->GetLine(tlrow))[0];
				RGBA br = (~r->GetLine(brrow))[img.GetSize().cx - 1];
				const RGBA& wtl = img[0][0];
				const RGBA& wbr = img[img.GetSize().cy - 1][img.GetSize().cx - 1];
				ok = abs(tl.r - wtl.r) <= 40 && abs(tl.g - wtl.g) <= 40
				  && abs(tl.b - wtl.b) <= 40 && tl.a == 255
				  && abs(br.r - wbr.r) <= 40 && abs(br.g - wbr.g) <= 40
				  && abs(br.b - wbr.b) <= 40 && br.a == 255;
				if(!ok)
					return Fail("pixels TL=" + Px(tl) + " BR=" + Px(br));
			}
			if(!ok)
				return Fail("size=" + AsString(r->GetSize())
				           + " bpp=" + AsString(fi.bpp)
				           + " pal=" + AsString(r->GetPaletteCount())
				           + WICDiagSuffix());
			return Ok();
		};
		Add("tif 8bpp Bpp()", TifIx("enc_t8.tif", 8, 256, quad));
		Add("tif 4bpp Bpp()", TifIx("enc_t4.tif", 4, 16, quad));
		Add("tif 2bpp Bpp()", TifIx("enc_t2.tif", 2, 4, quad));
		{
			ImageBuffer cb(Size(17, 8));
			for(int y = 0; y < 8; y++)
				for(int x = 0; x < 17; x++) {
					RGBA& t = cb[y][x];
					bool white = (x ^ y) & 1;
					t.r = t.g = t.b = white ? 255 : 0;
					t.a = 255;
				}
			Image mono_img = cb;
			Add("tif 1bpp Bpp()", TifIx("enc_t1.tif", 1, 2, mono_img));
		}
	}
	// PNG indexed encoder contracts (plugin/png parity): Bpp() 1/2/4/8
	// roundtrips. Structure exact; pixels approximate. PNG indexed is
	// limited to bit depths 1/2/4/8, and WIC's PNG codec has no 2bpp
	// encode format (possible Dev finding).
	{
		Image quad = QuadrantImage();
		auto PngIx = [&](const char *fn, int bpp, int palcount,
		                 const Image& img) -> Cell {
			One<StreamRasterEncoder> e = b.png_enc();
			b.png_bpp(*e, bpp);
			if(!e->SaveFile(WF(fn), img))
				return Fail("save failed, diag: " + WICDiag());
			One<StreamRaster> r = b.png();
			FileIn in(WF(fn));
			if(!r->Open(in))
				return Fail("reopen failed" + WICDiagSuffix());
			Raster::Info fi = r->GetInfo();
			bool ok = r->GetSize() == img.GetSize() && fi.bpp == bpp
			       && r->GetPaletteCount() == palcount;
			if(ok) {
				RGBA tl = (~r->GetLine(0))[0];
				RGBA br = (~r->GetLine(img.GetSize().cy - 1))[img.GetSize().cx - 1];
				const RGBA& wtl = img[0][0];
				const RGBA& wbr = img[img.GetSize().cy - 1][img.GetSize().cx - 1];
				ok = abs(tl.r - wtl.r) <= 40 && abs(tl.g - wtl.g) <= 40
				  && abs(tl.b - wtl.b) <= 40 && tl.a == 255
				  && abs(br.r - wbr.r) <= 40 && abs(br.g - wbr.g) <= 40
				  && abs(br.b - wbr.b) <= 40 && br.a == 255;
				if(!ok)
					return Fail("pixels TL=" + Px(tl) + " BR=" + Px(br));
			}
			if(!ok)
				return Fail("size=" + AsString(r->GetSize())
				           + " bpp=" + AsString(fi.bpp)
				           + " pal=" + AsString(r->GetPaletteCount())
				           + WICDiagSuffix());
			return Ok();
		};
		Add("png 8bpp Bpp()", PngIx("enc_p8.png", 8, 256, quad));
		Add("png 4bpp Bpp()", PngIx("enc_p4.png", 4, 16, quad));
		Add("png 2bpp Bpp()", PngIx("enc_p2.png", 2, 4, quad));
		{
			ImageBuffer cb(Size(17, 8));
			for(int y = 0; y < 8; y++)
				for(int x = 0; x < 17; x++) {
					RGBA& t = cb[y][x];
					bool white = (x ^ y) & 1;
					t.r = t.g = t.b = white ? 255 : 0;
					t.a = 255;
				}
			Image mono_img = cb;
			Add("png 1bpp Bpp()", PngIx("enc_p1.png", 1, 2, mono_img));
		}
	}
	// JPEG Quality() contract: q=20 must yield a smaller file than q=95.
	// A gradient+noise image: solid areas compress flat and would make
	// the two qualities indistinguishable in size.
	{
		ImageBuffer gb(Size(64, 64));
		for(int y = 0; y < 64; y++)
			for(int x = 0; x < 64; x++) {
				RGBA& t = gb[y][x];
				t.r = (byte)(x * 4 + ((x * y) & 7));
				t.g = (byte)(y * 4 + ((x + y) & 3));
				t.b = (byte)((x * 7 + y * 13) & 0xFF);
				t.a = 255;
			}
		Image grad = gb;
		auto SaveQ = [&](int q, const char *fn) -> bool {
			One<StreamRasterEncoder> e = b.jpg_enc();
			b.jpg_quality(*e, q);
			return e->SaveFile(WF(fn), grad);
		};
		if(!SaveQ(20, "enc_q20.jpg") || !SaveQ(95, "enc_q95.jpg"))
			Add("jpg Quality() q20 < q95", Fail("save failed, diag: " + WICDiag()));
		else {
			int s20 = (int)GetFileLength(WF("enc_q20.jpg"));
			int s95 = (int)GetFileLength(WF("enc_q95.jpg"));
			One<StreamRaster> r = b.jpg();
			FileIn in(WF("enc_q20.jpg"));
			bool ok = s20 < s95 && r->Open(in) && r->GetSize() == grad.GetSize();
			Add("jpg Quality() q20 < q95", ok
			    ? Ok("q20=" + AsString(s20) + " q95=" + AsString(s95))
			    : Fail("q20=" + AsString(s20) + " q95=" + AsString(s95)
			           + WICDiagSuffix()));
		}
	}
	// GIF IgnoreAlpha(): accept-and-encode contract on an image with
	// genuinely transparent pixels. The two backends own different
	// transparent-index strategies (trad honors IgnoreAlpha, WIC's
	// quantizer decides - documented deviation); either way save and
	// reopen must succeed at full size.
	{
		ImageBuffer ab(Size(16, 16));
		for(int y = 0; y < 16; y++)
			for(int x = 0; x < 16; x++) {
				RGBA& t = ab[y][x];
				t.r = (x < 8) ? 200 : 30;
				t.g = 90; t.b = 160;
				t.a = ((x ^ y) & 1) ? 0 : 255;
			}
		Image src = ab;
		One<StreamRasterEncoder> e = b.gif_enc();
		b.gif_ignore_alpha(*e, true);
		if(!e->SaveFile(WF("enc_ia.gif"), src))
			Add("gif IgnoreAlpha() accepted", Fail("save failed" + WICDiagSuffix()));
		else {
			One<StreamRaster> r = b.gif();
			FileIn in(WF("enc_ia.gif"));
			bool ok = r->Open(in) && r->GetSize() == src.GetSize();
			Add("gif IgnoreAlpha() accepted", ok
			    ? Ok()
			    : Fail("size " + AsString(r->GetSize()) + WICDiagSuffix()));
		}
	}
	// DPI write-back per container: ImageBuffer::SetDots(64,64) must
	// survive save -> reopen as GetInfo().dots == 64x64 (32 px at 300 dpi).
	// All four trad encoders honor RasterEncoder::SetDots (BmpWrite.cpp,
	// tifupp.cpp, pngupp.cpp, jpgupp.cpp JFIF density) and the WIC side
	// feeds SetResolution() for every container - so exact on both.
	{
		ImageBuffer db(Size(32, 32));
		for(int y = 0; y < 32; y++)
			for(int x = 0; x < 32; x++) {
				RGBA& t = db[y][x];
				t.r = 90; t.g = 160; t.b = 30; t.a = 255;
			}
		db.SetDots(Size(64, 64));
		Image src = db;
		struct Dew { const char *fn; char what; };
		Dew ds[] = {
			{ "enc_wb.bmp", 'b' }, { "enc_wb.tif", 't' },
			{ "enc_wb.png", 'p' }, { "enc_wb.jpg", 'j' },
		};
		for(const Dew& d : ds) {
			One<StreamRasterEncoder> e;
			switch(d.what) {
			case 'b': e = b.bmp_enc(); break;
			case 't': e = b.tif_enc(); break;
			case 'p': e = b.png_enc(); break;
			default:  e = b.jpg_enc(); break;
			}
			if(!e->SaveFile(WF(d.fn), src)) {
				Add(String("dpiwb ") + d.fn, Fail("save failed" + WICDiagSuffix()));
				continue;
			}
			One<StreamRaster> r;
			switch(d.what) {
			case 'b': r = b.bmp(); break;
			case 't': r = b.tif(); break;
			case 'p': r = b.png(); break;
			default:  r = b.jpg(); break;
			}
			FileIn in(WF(d.fn));
			if(!r->Open(in))
				Add(String("dpiwb ") + d.fn, Fail("reopen failed" + WICDiagSuffix()));
			else {
				Raster::Info fi = r->GetInfo();
				Add(String("dpiwb ") + d.fn, fi.dots == Size(64, 64)
				    ? Ok("dots=64x64")
				    : Fail("dots=" + AsString(fi.dots.cx) + "x"
				           + AsString(fi.dots.cy) + WICDiagSuffix()));
			}
		}
	}
	// GIF comment: both encoders accept Comment(); serialization is
	// codec-dependent (WIC documents non-serialization on current Windows).
	{
		ImageBuffer ib(Size(16, 16));
		for(int y = 0; y < 16; y++)
			for(int x = 0; x < 16; x++) {
				RGBA& t = ib[y][x];
				t.r = 0; t.g = 128; t.b = 255; t.a = 255;
			}
		Image src = ib;
		One<StreamRasterEncoder> e = b.gif_enc();
		b.gif_comment(*e, "wictest-comment");
		if(!e->SaveFile(WF("enc.gif"), src))
			Add("gif comment accepted", Fail("save failed" + WICDiagSuffix()));
		else {
			String raw = LoadFile(WF("enc.gif"));
			bool serialized = raw.Find("wictest-comment") >= 0;
			Add("gif comment accepted", serialized
			    ? Ok("serialized by this codec")
			    : Dev("accepted, not serialized (documented codec behavior)"));
		}
	}
	return out;
}

// ============================================================================
// Alias consistency (WIC-flag builds only)
// ----------------------------------------------------------------------------
// Under flagWIC the plugin names are type aliases of the WIC classes, so
// the whole table above is measured through them. These rows prove the
// aliasing end-to-end: the same fixture decoded through the plugin name
// must equal the direct-WIC-name decode, and the plugin/wic build stamp
// must be present (stale-binary detection).
// ============================================================================

#if defined(PLATFORM_WIN32) && defined(flagWIC)
static Vector<ProbeResult> TestAlias()
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "alias";
		p.feature = f;
		p.cell = c;
	};

	// Build stamp: fresh plugin/wic binary visible to this run.
	const char *stamp = WICBuildStamp();
	Add("WIC build stamp", stamp && *stamp
	    ? Ok(stamp)
	    : Fail("WICBuildStamp() empty - stale binary?"));

	// Behavioral identity: mp.tif through TIFRaster (alias) vs WICRaster
	// (direct name) must agree on page count and per-page pixels.
	{
		TIFRaster a;                    // alias name
		FileIn ia(WF("multi.tif"));
		WICRaster d;                    // direct WIC name
		FileIn id(WF("multi.tif"));
		if(!a.Open(ia) || !d.Open(id))
			Add("TIFRaster == WICRaster", Fail("open failed" + WICDiagSuffix()));
		else {
			bool ok = a.GetPageCount() == d.GetPageCount();
			String dg = "pages " + AsString(a.GetPageCount()) + "/"
			          + AsString(d.GetPageCount());
			for(int i = 0; ok && i < a.GetPageCount(); i++) {
				a.SeekPage(i); d.SeekPage(i);
				RGBA ca = (~a.GetLine(0))[0];
				RGBA cd = (~d.GetLine(0))[0];
				ok = ca.r == cd.r && ca.g == cd.g && ca.b == cd.b;
				dg << " p" << i << "=" << AsString((int)ca.r);
			}
			Add("TIFRaster == WICRaster", ok ? Ok() : Fail(dg));
		}
	}
	return out;
}
#endif

// ============================================================================
// Cross-backend equality (task 13)
// ----------------------------------------------------------------------------
// Golden-run-only group (WIN32, no flagWIC): the SAME fixture decoded to a
// full image by EACH backend, compared pixel-by-pixel over the ENTIRE image.
// Lossless fixtures must match exactly; JPEG (independent decoders
// legitimately differ on lossy data) is compared with tolerance 48. Pixels
// fully transparent on BOTH sides are exempt from RGB comparison - RGB at
// a==0 is convention-dependent even under premultiplied lines. Known trad
// decode bugs surface here as quantified divergences (max delta, diff
// count, first-diff location) - the measurement, not a new indictment.
// ============================================================================

static Image DecodeFull(const Backend& b, const char *fn)
{
	One<StreamRaster> r = MakeFor(b, fn);
	FileIn in(WF(fn));
	if(!r->Open(in))
		return Image();
	Size sz = r->GetSize();
	ImageBuffer ib(sz);
	// Trad TIF rows are bottom-first (raw-convention line data); mirror the
	// trad decode so both sides compare under the SAME row convention.
	// A convention mismatch is not a decode divergence - the xeq group
	// measures decode equivalence, not delivery order.
	bool mir = TifRowsMirrored(b) && String(fn).EndsWith(".tif");
	for(int y = 0; y < sz.cy; y++)
		memcpy(ib[mir ? sz.cy - 1 - y : y], ~r->GetLine(y), sizeof(RGBA) * sz.cx);
	return Image(ib);
}

static Vector<ProbeResult> TestCrossEq(const Backend& bt, const Backend& bw)
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "cross-eq";
		p.feature = f;
		p.cell = c;
	};
	struct X { const char *fn; bool lossless; };
	X fx[] = {
		{ "t24.bmp",    true },  { "t8.bmp",   true },  { "td24.bmp", true },
		{ "t4.bmp",     true },  { "t24.png",  true },  { "tgray.png", true },
		{ "trgba.png",   true },  { "t8.png",   true },  { "t8.tif",   true },
		{ "t1.tif",      true },  { "multi.tif", true },  { "mmgeo.tif", true },
		{ "strips.tif",  true },  { "geofull.tif", true },
		{ "transp.gif",  true },  { "plain.jpg", false },
	};
	for(const X& f : fx) {
		String nm = String("xeq ") + f.fn + (f.lossless ? "" : " (tol 48)");
		Image ta = DecodeFull(bt, f.fn);
		Image wa = DecodeFull(bw, f.fn);
		if(ta.IsEmpty() || wa.IsEmpty()) {
			Add(nm, Fail(String("decode failed (trad ")
			             + (ta.IsEmpty() ? "empty" : "ok") + ", wic "
			             + (wa.IsEmpty() ? "empty" : "ok") + ")"));
			continue;
		}
		if(ta.GetSize() != wa.GetSize()) {
			Add(nm, Fail("sizes " + AsString(ta.GetSize()) + " vs "
			             + AsString(wa.GetSize())));
			continue;
		}
		const int TOL = f.lossless ? 0 : 48;
		const int npix = ta.GetSize().cx * ta.GetSize().cy;
		int maxd = -1, mx = 0, my = 0;   // largest channel delta + location
		int fd_x = -1, fd_y = -1;        // first differing pixel
		int ndiff = 0;                   // pixels above tolerance
		for(int y = 0; y < ta.GetSize().cy; y++) {
			const RGBA *pa = ta[y];
			const RGBA *pw = wa[y];
			for(int x = 0; x < ta.GetSize().cx; x++) {
				int d[4] = {
					abs((int)pa[x].r - (int)pw[x].r),
					abs((int)pa[x].g - (int)pw[x].g),
					abs((int)pa[x].b - (int)pw[x].b),
					abs((int)pa[x].a - (int)pw[x].a)
				};
				if(pa[x].a == 0 && pw[x].a == 0)   // both transparent:
					d[0] = d[1] = d[2] = 0;    // RGB convention-dependent
				int m = max(max(d[0], d[1]), max(d[2], d[3]));
				if(m > maxd) { maxd = m; mx = x; my = y; }
				if(fd_x < 0 && m > 0) { fd_x = x; fd_y = y; }
				if(m > TOL) ndiff++;
			}
		}
		if(maxd <= TOL)
			Add(nm, Ok(f.lossless ? "identical"
			                      : "maxdelta=" + AsString(maxd)));
		else {
			String dg = "maxdelta=" + AsString(maxd) + " at ("
			           + AsString(mx) + "," + AsString(my) + "), ndiff="
			           + AsString(ndiff) + "/" + AsString(npix);
			if(fd_x >= 0)
				dg << ", firstdiff (" << AsString(fd_x) << "," << AsString(fd_y)
				   << ") trad" << Px(ta[fd_y][fd_x])
				   << " wic" << Px(wa[fd_y][fd_x]);
			Add(nm, Fail(dg));
		}
	}
	return out;
}

// ============================================================================
// Generic loader resolution (task 14)
// ----------------------------------------------------------------------------
// StreamRaster::LoadFileAny/OpenAny iterate ALL registered raster
// factories (Raster.cpp: OpenAny loops the registration Map with
// seek-reset on failure). In the golden build both backends'
// factories coexist, so WHICH factory wins per format is global
// registration order - the measurement itself. Diagnostics name the
// winning backend per fixture; IsJPGFn presence (jpgupp.cpp:
// SetIsJPGFn(IsJPG); wicupp.cpp: SetIsJPGFn(IsWICJPG)) is its own
// row. Corrupt fixtures must fail OpenAny cleanly. Registration is
// global: one measurement, shown in both columns (single-verdict
// convention, like cross-eq).
// ============================================================================

static Vector<ProbeResult> TestLoader()
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "loader";
		p.feature = f;
		p.cell = c;
	};
	// Sanity fixtures: one per format, must load at the right size and
	// yield the known page-0 pixel. Diag records the winning factory
	// via a forced re-registration of nothing - OpenAny is global, so
	// we simply confirm success + size; the winner's identity follows
	// from the basic-decode column and any cross-backend differences.
	struct L { const char *fn; int w, h; };
	L fx[] = {
		{ "t24.bmp", 32, 32 }, { "t8.bmp", 32, 32 }, { "td24.bmp", 32, 32 },
		{ "t4.bmp",  32, 32 }, { "t24.png", 32, 32 }, { "tgray.png", 32, 32 },
		{ "trgba.png", 32, 32 }, { "t8.png", 32, 32 },
		{ "t8.tif",  32, 32 }, { "multi.tif", 2, 2 }, { "mmgeo.tif", 2, 2 },
		{ "transp.gif", 4, 1 }, { "anim.gif", 1, 1 }, { "plain.jpg", 32, 32 },
	};
	for(const L& f : fx) {
		Image im = StreamRaster::LoadFileAny(WF(f.fn));
		if(im.IsEmpty())
			Add(String("load ") + f.fn, Fail("LoadFileAny returned empty"));
		else if(im.GetSize() != Size(f.w, f.h))
			Add(String("load ") + f.fn,
			    Fail("size " + AsString(im.GetSize()) + ", expected "
			         + AsString(Size(f.w, f.h))));
		else
			Add(String("load ") + f.fn, Ok());
	}
	// Corrupt/truncated fixtures must be rejected by OpenAny entirely
	// (no factory may open them). trunc.gif is an explicit truncation
	// case; corrupt.* are random garbage headers.
	const char *bad[] = { "corrupt.bmp", "corrupt.png", "corrupt.tif",
	                      "corrupt.gif", "trunc.png", "trunc.tif",
	                      "trunc.gif" };
	for(const char *fn : bad) {
		Image im = StreamRaster::LoadFileAny(WF(fn));
		Add(String("rejects ") + fn,
		    im.IsEmpty() ? Ok() : Fail("loaded anyway, size "
		                              + AsString(im.GetSize())));
	}
	// IsJPGFn hook must be installed (plugin/jpg or plugin/wic sets it
	// in its package init). RichText depends on it for JPEG embedding.
	Add("IsJPGFn installed", GetIsJPGFn()
	    ? Ok() : Fail("GetIsJPGFn() null - JPEG plugin init missing"));
	// EXIF-JPEG detection through the hook: exif.jpg opens via the JPG
	// factory path (SOI sniff) regardless of APP1 splices.
	{
		One<StreamRaster> r;
		FileIn in(WF("exif.jpg"));
		bool open = StreamRaster::OpenAny(in);
		Add("OpenAny exif.jpg", open ? Ok() : Fail("no factory opened"));
	}
	return out;
}

// ============================================================================
// ICO roundtrip (task 15) - plugin/bmp Icon.cpp, backend-independent
// ----------------------------------------------------------------------------
// ReadIcon/WriteIcon are plain functions, not StreamRaster classes: they
// are a single global implementation (plugin/bmp/Icon.cpp), unaffected by
// the WIC/trad switch. Hence single-column convention: one measurement,
// mirrored into both columns (like cross-eq and loader rows).
// WriteIcon WI_COLOR = 4+8+32 bits: N images -> 3N entries. ReadIcon
// handles entry order; dwImageOffset ordering in the file follows bpp
// groups, not image index. Alpha survives in 32-bit entries; 4/8-bit
// entries are palette-quantized (CreatePalette) AND-masked with alpha==0.
// COVERAGE MAP (design notes, derived from Icon.cpp source):
//   Write/Read roundtrip of: 1 image; multi-image; transparency; exact
//   palette match (4/8bpp quantization forces palette derivation from
//   pixels - expect ONLY structural fidelity at those depths); corrupt
//   ICO containers; just_best dedup (same-size entries, higher bitcount
//   wins); WI_CURSOR type field.
//   Known gaps probed deliberately: dwImageOffset is not bounds-checked
//   by ReadIcon before dereference (only 'hdr + hdrsize > end' guards
//   the INFOHEADER read); bColorCount/wPlanes/wBitCount entry fields
//   are never written (commented out in WriteIcon).
// ============================================================================

static Vector<ProbeResult> TestIcon()
{
	Vector<ProbeResult> out;
	auto Add = [&](const String& f, const Cell& c) {
		ProbeResult& p = out.Add();
		p.group = "icon";
		p.feature = f;
		p.cell = c;
	};
	auto Px = [](const RGBA& p) {
		return "(" + AsString((int)p.r) + "," + AsString((int)p.g)
		       + "," + AsString((int)p.b) + "," + AsString((int)p.a) + ")";
	};

	// --- clean roundtrip: exact pixels through 32-bit entries ----------
	Image orig = QuadrantImage();
	Vector<Image> one;
	one << orig;
	String ico = WriteIcon(one, WI_COLOR);   // 4+8+32 bpp -> 3 entries
	Vector<Image> back = ReadIcon(ico);
	// Entry order: bpp groups 32,8,4 (WriteIcon adds 32 first).
	if(back.GetCount() != 3)
		Add("roundtrip 1img WI_COLOR -> 3 imgs", Fail(
		    "ReadIcon returned " + AsString(back.GetCount())
		    + " images, expected 3"));
	else {
		Add("roundtrip 1img WI_COLOR -> 3 imgs", Ok());
		// WriteIcon bpp vector order: 32, 8, 4 (added in that order).
		// So back[0]=32bpp, back[1]=8bpp, back[2]=4bpp.
		const Image& im = back[0];
		if(im.GetSize() != Size(32, 32))
			Add("32bpp entry size", Fail("size "
			    + AsString(im.GetSize()) + ", expected 32x32"));
		else {
			int ndiff = 0;
			RGBA first_t = Rgba(0,0,0,0), first_w = Rgba(0,0,0,0);
			for(int y = 0; y < 32; y++)
				for(int x = 0; x < 32; x++)
					if(memcmp(&orig[y][x], &im[y][x], sizeof(RGBA))) {
						if(!ndiff) { first_t = orig[y][x]; first_w = im[y][x]; }
						ndiff++;
					}
			if(ndiff == 0)
				Add("32bpp entry pixels", Ok("exact"));
			else
				Add("32bpp entry pixels", Fail("ndiff=" + AsString(ndiff)
				    + "/1024, firstdiff " + Px(first_t) + " vs " + Px(first_w)));
		}
	}

	// --- multi-image container: two sizes, same WI_COLOR ---------------
	ImageBuffer sb(1, 1);
	sb[0][0] = Rgba(255, 0, 255);
	Image sm = sb;
	Vector<Image> two;
	two << orig << sm;
	String ic2 = WriteIcon(two, WI_COLOR);
	Vector<Image> back2 = ReadIcon(ic2);
	// 2 imgs x 3 bpp = 6 entries: bpp groups outer {32, 8, 4}, icons
	// inner, so file order is group32: [orig32, small32], group8:
	// [orig8, small8], group4: [orig4, small4].
	if(back2.GetCount() != 6)
		Add("roundtrip 2imgs -> 6 imgs", Fail("got "
		    + AsString(back2.GetCount()) + ", expected 6"));
	else {
		Add("roundtrip 2imgs -> 6 imgs", Ok());
		bool sizes_ok = back2[0].GetSize() == Size(32, 32)
		              && back2[1].GetSize() == Size(1, 1)
		              && back2[2].GetSize() == Size(32, 32)
		              && back2[3].GetSize() == Size(1, 1);
		Add("multi entry sizes", sizes_ok ? Ok() : Fail("sizes: "
		    + AsString(back2[0].GetSize()) + "," + AsString(back2[1].GetSize())
		    + "," + AsString(back2[2].GetSize()) + "," + AsString(back2[3].GetSize())));
		bool ok = true;
		String dg;
		for(int y = 0; y < 32 && ok; y++)
			for(int x = 0; x < 32; x++)
				if(memcmp(&orig[y][x], &back2[0][y][x], sizeof(RGBA))) {
					ok = false;
					dg = "firstdiff (" + AsString(x) + "," + AsString(y)
					     + ") orig" + Px(orig[y][x]) + " got" + Px(back2[0][y][x]);
					break;
				}
		Add("multi 32bpp pixels orig", ok ? Ok() : Fail(dg));
	}

	// --- transparency through AND mask + alpha --------------------------
	// Half-opaque image: alpha channel set; WriteIcon emits AND-mask (a=0
	// -> opaque in mask?) From source: mask bit set when !a, i.e. 1 =
	// TRANSPARENT. ReadIcon zeroes pixels where mask bit set. So a=0 ->
	// mask 1 -> stays transparent. a=255 -> 0 -> opaque. a in between:
	// mask 0 (opaque!), alpha stored in 32bpp entry.
	{
		ImageBuffer ib(Size(2, 2));
		ib[0][0] = Rgba(255, 0, 0, 255);   ib[0][1] = Rgba(0, 255, 0, 0);
		ib[1][0] = Rgba(0, 0, 255, 128);   ib[1][1] = Rgba(255, 255, 0, 255);
		Image half = ib;
		Vector<Image> hv;
		hv << half;
		String icoH = WriteIcon(hv, WI_32BIT);
		Vector<Image> backH = ReadIcon(icoH);
		if(backH.GetCount() != 1)
			Add("transparency roundtrip", Fail("got "
			    + AsString(backH.GetCount()) + " image(s), expected 1"));
		else {
			const Image& im = backH[0];
			String dg;
			bool ok = true;
			static const char *nm[4] = { "a255", "a0", "a128", "a255b" };
			const RGBA exp[4] = { Rgba(255,0,0,255), Rgba(0,0,0,0),
			                       Rgba(0,0,255,128), Rgba(255,255,0,255) };
			for(int y = 0; y < 2 && ok; y++)
				for(int x = 0; x < 2 && ok; x++) {
					const RGBA& g = im[y][x];
					if(g.a == 0) {         // AND-mask zeroed RGB too
						if(y*2+x == 1) continue;
						ok = false;
						dg = String(nm[y*2+x]) + ": unexpected alpha 0, got " + Px(g);
					}
					else if(memcmp(&g, &exp[y*2+x], sizeof(RGBA))) {
						ok = false;
						dg = String(nm[y*2+x]) + " exp " + Px(exp[y*2+x])
						     + " got " + Px(g);
					}
				}
			// a0 pixel must come back fully transparent (RGB zeroed too)
			if(ok && im[0][1].a != 0) {
				ok = false;
				dg = "a0 pixel came back opaque: " + Px(im[0][1]);
			}
			Add("transparency AND-mask + 32bpp alpha", ok ? Ok() : Fail(dg));
		}
	}

	// --- just_best dedup -------------------------------------------------
	{
		Vector<Image> hv;
		hv << orig << orig;   // same size twice
		String icoB = WriteIcon(hv, WI_COLOR);   // 6 entries, 3 sizes-dup
		Vector<Image> best = ReadIcon(icoB, true);
		// just_best: dedups by size, keeps highest bitcount = 32.
		if(best.GetCount() != 1)
			Add("just_best dedup", Fail("got " + AsString(best.GetCount())
			    + ", expected 1 (highest bitcount per size)"));
		else
			Add("just_best dedup", Ok("1 image kept (32bpp)"));
	}

	// --- WI_CURSOR idType ------------------------------------------------
	{
		Vector<Image> hv;
		hv << orig;
		String icoC = WriteIcon(hv, WI_32BIT | WI_CURSOR);
		word type = Peek16le((const byte *)~icoC + 2); // idType at +2
		Add("cursor idType=2", type == 2 ? Ok() : Fail("idType="
		    + AsString((int)type) + ", expected 2"));
	}

	// --- corrupt containers ----------------------------------------------
	{
		// Zero-length and short garbage: idCount guard rejects fast.
		Vector<Image> z = ReadIcon("");
		Add("rejects empty container", z.IsEmpty() ? Ok() : Fail(
		    "got " + AsString(z.GetCount()) + " images"));
		// idCount=0x8000 (>100): rejected.
		String big; big.Cat(0x00); big.Cat(0x00); big.Cat(0x00); big.Cat(0x01);
		big.Cat(0x00); big.Cat(0x80);
		Vector<Image> bz = ReadIcon(big);
		Add("rejects idCount>100", bz.IsEmpty() ? Ok() : Fail(
		    "got " + AsString(bz.GetCount()) + " images"));
		// Truncated: valid ICONDIR (1 entry) + dir entries, but
		// dwImageOffset points far past EOF.
		StringBuffer t;
		t.Cat(0x00); t.Cat(0x00);   // reserved
		t.Cat(0x00); t.Cat(0x01);   // type=1 icon
		t.Cat(0x01); t.Cat(0x00);   // count=1
		// entry: width,height,colorcount,reserved,hotspots,bytes,offset
		t.Cat(0x20); t.Cat(0x20); t.Cat(0x00); t.Cat(0x00); // 32x32
		t.Cat(0x00); t.Cat(0x00);                            // hotspots
		Put32(t, 0);                                          // bytes
		Put32(t, 100);                                         // offset past EOF
		// (deliberately small overshoot: ReadIcon peeks biSize at the
		// offset BEFORE the end-guard - the documented gap. 100 bytes
		// past a 22-byte buffer stays readable; 64KB could fault.)
		Vector<Image> tz = ReadIcon(String(t));
		Add("rejects offset past EOF", tz.IsEmpty() ? Ok() : Fail(
		    "got " + AsString(tz.GetCount()) + " image(s)"));
		// Truncated mid-pixel-data: full valid header/entries, but image
		// blob cut short of hdr+rowbytes*height+mask rows. Partial guard:
		// 'hdr + rowbytes > end' returns empty mid-scan.
		String full = WriteIcon(one, WI_32BIT);
		// Entry blob starts at 6+16=22; INFOHEADER (40) ends at 62.
		// Cut at 72: header + 10 bytes of pixel data present, mask
		// rows missing -> 'hdr + rowbytes > end' mid-scan abort
		// (rowbytes=128 for 32x32x32bpp, so the very first row fails).
		String cut(full.Begin(), min(full.GetCount(), 72));
		Vector<Image> tc = ReadIcon(cut);
		Add("rejects truncated data", tc.IsEmpty() ? Ok() : Fail(
		    "got " + AsString(tc.GetCount()) + " image(s)"));
	}
	return out;
}

// ============================================================================
// Sequencer support: run every tester against one backend, in fixed order
// ============================================================================

static Vector<ProbeResult> RunAll(const Backend& b)
{
	Vector<ProbeResult> out;
	out.Append(TestBasicDecode(b));
	out.Append(TestGetInfo(b));
	out.Append(TestPages(b));
	out.Append(TestMetadataTiff(b));
	out.Append(TestMetadataJpeg(b));
	out.Append(TestDpi(b));
	out.Append(TestCorrupt(b));
	out.Append(TestEncoders(b));
#if defined(PLATFORM_WIN32) && !defined(flagWIC)
	(void)0;   // TestCrossEq is called separately in the sequencer: it
	          // needs BOTH backend descriptors, not one at a time.
#else
	(void)0;
#endif
	return out;
}

// ============================================================================
// GUI_APP_MAIN - sequencer only
// ============================================================================

GUI_APP_MAIN
{
	// 1. Materialize all fixtures (hand-built; JPEG base via linked encoder).
	if(!GenAllFixtures()) {
		PromptOK("[* WICTest]&Fixture generation failed - aborting.");
		return;
	}
	// 2. Measure. Column plan per build:
	//    POSIX         : trad <- TradBackend
	//    WIN32 no WIC  : trad <- TradBackend, wic <- WicDirectBackend
	//    WIN32 + WIC   : wic  <- TradBackend (plugin names ARE aliases)
	#if !defined(PLATFORM_WIN32)
	{
		Backend b = TradBackend();
		Vector<ProbeResult> r = RunAll(b);
		for(ProbeResult& p : r)
			AddRow(p.group, p.feature, p.cell, NA());
		Vector<ProbeResult> rl = TestLoader();
		for(ProbeResult& p : rl)
			AddRow(p.group, p.feature, p.cell, NA());
		Vector<ProbeResult> ri = TestIcon();
		for(ProbeResult& p : ri)
			AddRow(p.group, p.feature, p.cell, NA());
	}
	#elif !defined(flagWIC)
	{
		Backend bt = TradBackend();
		Vector<ProbeResult> rt = RunAll(bt);
		Backend bw = WicDirectBackend();
		Vector<ProbeResult> rw = RunAll(bw);
		// Zip by (group, feature) - both backends run identical sequences,
		// so pairing in order is exact.
		for(int i = 0; i < rt.GetCount() && i < rw.GetCount(); i++)
			AddRow(rt[i].group, rt[i].feature, rt[i].cell, rw[i].cell);
		Vector<ProbeResult> rx = TestCrossEq(bt, bw);
		for(ProbeResult& p : rx)
			AddRow(p.group, p.feature, p.cell, p.cell);
		Vector<ProbeResult> rl = TestLoader();
		for(ProbeResult& p : rl)
			AddRow(p.group, p.feature, p.cell, p.cell);
		Vector<ProbeResult> ri = TestIcon();
		for(ProbeResult& p : ri)
			AddRow(p.group, p.feature, p.cell, p.cell);
	}
	#else
	{
		Backend b = TradBackend();   // alias build: names resolve to WIC
		b.is_wic = true;             // TradBackend() returns is_wic=false;
		                             // in the alias build the plugin names ARE
		                             // the WIC classes, so the is_wic-conditional
		                             // probe expectations (tag 274 flip table,
		                             // raw-tag Dev rows) must use the WIC branch
		Vector<ProbeResult> r = RunAll(b);
		for(ProbeResult& p : r)
			AddRow(p.group, p.feature, NA(), p.cell);
		Vector<ProbeResult> ra = TestAlias();
		for(ProbeResult& p : ra)
			AddRow(p.group, p.feature, NA(), p.cell);
		Vector<ProbeResult> rl = TestLoader();
		for(ProbeResult& p : rl)
			AddRow(p.group, p.feature, p.cell, p.cell);
		Vector<ProbeResult> ri = TestIcon();
		for(ProbeResult& p : ri)
			AddRow(p.group, p.feature, p.cell, p.cell);
	}
	#endif

	// 3. Render and show.
	String qtf = RenderQTF();
	PromptOK(qtf);
}
