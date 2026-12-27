#pragma once

// Minimal TIFF IFD reader, sufficient for GeoTIFF tag extraction. We parse
// the file ourselves because WIC's query system does not expose arbitrary
// IFD tags on all Windows builds (empirically verified: frame- and
// container-level readers, all path dialects, both cache modes).
//
// Limited on purpose: types 1 (BYTE), 2 (ASCII), 3 (SHORT), 4 (LONG),
// 12 (DOUBLE). Count arrays supported up to a sane cap. Multi-page: parses
// the IFD chain and keeps per-page tag maps. Per-tag payload capped at 1 MB;
// IFD chain capped at 256 pages.

namespace Upp {

struct WicIFDTag {
	word  tag;
	word  type;
	dword count;
	Value value;      // int, double, String, or ValueArray of those
};

class WicIFDParser {
	const byte *p = NULL;
	int    len = 0;
	bool   le = true;

	word  W16(int off) const  { return le ? word(p[off] | (p[off + 1] << 8))
	                                     : word((p[off] << 8) | p[off + 1]); }
	dword W32(int off) const  { return le
		? dword(p[off]) | (dword(p[off + 1]) << 8) | (dword(p[off + 2]) << 16) | (dword(p[off + 3]) << 24)
		: (dword(p[off]) << 24) | (dword(p[off + 1]) << 16) | (dword(p[off + 2]) << 8) | dword(p[off + 3]); }

	double W64(int off) const
	{
		byte buf[8];
		memcpy(buf, p + off, 8);
		if(!le) {
			byte t;
			t = buf[0]; buf[0] = buf[7]; buf[7] = t;
			t = buf[1]; buf[1] = buf[6]; buf[6] = t;
			t = buf[2]; buf[2] = buf[5]; buf[5] = t;
			t = buf[3]; buf[3] = buf[4]; buf[4] = t;
		}
		double d;
		memcpy(&d, buf, 8);
		return d;
	}

	static int TypeSize(int type)
	{
		switch(type) {
		case 1:  case 2: return 1;   // BYTE, ASCII
		case 3: return 2;           // SHORT
		case 4: return 4;           // LONG
		case 5: return 8;           // RATIONAL (two LONGs)
		case 12: return 8;          // DOUBLE
		}
		return -1;
	}

	Value ReadScalar(int off, int type) const
	{
		switch(type) {
		case 1:  return (int)p[off];
		case 2:  return (int)p[off];
		case 3:  return (int)W16(off);
		case 4:  return (int)W32(off);
		case 5:  {                    // RATIONAL: two LONGs; a zero
			dword den = W32(off + 4); // denominator yields the numerator,
			return (double)W32(off) / (den ? den : 1); // like plugin/jpg's ExifF5
		}
		case 12: return W64(off);
		}
		return Value();
	}

public:
	Vector<Array<WicIFDTag>> ifds;   // one tag list per TIFF page/IFD

	bool Parse(const String& data)
	{
		ifds.Clear();
		p = (const byte *)~data;
		len = data.GetCount();
		if(len < 8)
			return false;
		if(p[0] == 'I' && p[1] == 'I')
			le = true;
		else if(p[0] == 'M' && p[1] == 'M')
			le = false;
		else
			return false;
		if(W16(2) != 42)
			return false;
		dword offset = W32(4);
		int guard = 0;
		while(offset && guard++ < 256) {
			if(offset > (dword)(len - 2))
				break;
			int off = (int)offset;
			int n = W16(off);
			int64 eend = (int64)off + 2 + (int64)n * 12 + 4;
			if(eend > len)
				break;
			Array<WicIFDTag> ifd;
			for(int i = 0; i < n; i++) {
				int e = off + 2 + i * 12;
				WicIFDTag t;
				t.tag   = W16(e);
				t.type  = W16(e + 2);
				t.count = W32(e + 4);
				int ts = TypeSize(t.type);
				if(ts < 1)
					continue;
				int64 total = (int64)t.count * ts;
				if(total < 1 || total > (1 << 20))
					continue;
				int voff = total <= 4 ? e + 8 : (int)W32(e + 8);
				if(voff < 0 || voff + total > len)
					continue;
				if(t.type == 5) {   // RATIONAL: preserve RAW {num,den} pairs
					// (task 47e vocabulary contract) instead of reducing
					// to a double. Flat layout: count==1 -> {n, d};
					// multi-count -> {n1, d1, n2, d2, ...}. Zero
					// denominators stay zero (raw semantics - reduction
					// is the consumer's business). RIPPLE AUDIT 47e: no
					// geo/page-key consumer reads type 5 (GKD=3, ASCII=2,
					// all geo geometry=12) - this branch is new-surface
					// only. NOTE: multi-count pairs land here too, so
					// ReadScalar case 5 is no longer reachable from the
					// parser (kept for the count==1 dead path safety).
					ValueArray va;
					for(dword i2 = 0; i2 < t.count; i2++) {
						va.Add((int)W32(voff + int(i2) * 8));
						va.Add((int)W32(voff + int(i2) * 8 + 4));
					}
					t.value = Value(va);
				}
				else if(t.type == 2) { // ASCII: single string
					String s((const char *)p + voff, (int)t.count);
					int z = s.Find('\0');
					if(z >= 0)
						s.Trim(z);
					t.value = s;
				}
				else if(t.count == 1) {
					t.value = ReadScalar(voff, t.type);
				}
				else {
					ValueArray va;
					for(dword i2 = 0; i2 < t.count; i2++)
						va.Add(ReadScalar(voff + int(i2) * ts, t.type));
					t.value = Value(va);
				}
				ifd.Add(t);
			}
			ifds.Add(pick(ifd));
			offset = W32((int)eend - 4);
		}
		return ifds.GetCount() > 0;
	}

	const WicIFDTag *Find(int ifdi, int tag) const
	{
		if(ifdi < 0 || ifdi >= ifds.GetCount())
			return NULL;
		for(const WicIFDTag& t : ifds[ifdi])
			if(t.tag == tag)
				return &t;
		return NULL;
	}
};

} // namespace Upp
