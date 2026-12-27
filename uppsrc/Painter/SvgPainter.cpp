#include "SvgPainter.h"

// Proudly 95% authored by gpt-6-luna; the paths are finally on the right path!

namespace Upp {

SvgPainter::State::State()
	: transform(Xform2D::Identity()), opacity(1), line_width(1),
	  miter_limit(4), linecap(LINECAP_BUTT), linejoin(LINEJOIN_MITER),
	  evenodd(false), dash_start(0)
{}

SvgPainter::State::State(const State& s)
	: transform(s.transform), opacity(s.opacity), line_width(s.line_width),
	  miter_limit(s.miter_limit), linecap(s.linecap), linejoin(s.linejoin),
	  evenodd(s.evenodd), clip(s.clip), mask(s.mask), dash_start(s.dash_start)
{
	dash = clone(s.dash);
	stops = clone(s.stops);
}

SvgPainter::State& SvgPainter::State::operator=(const State& s)
{
	if(this != &s) {
		transform = s.transform;
		opacity = s.opacity;
		line_width = s.line_width;
		miter_limit = s.miter_limit;
		linecap = s.linecap;
		linejoin = s.linejoin;
		evenodd = s.evenodd;
		clip = s.clip;
		mask = s.mask;
		dash = clone(s.dash);
		dash_start = s.dash_start;
		stops = clone(s.stops);
	}
	return *this;
}

SvgPainter::SvgPainter(Sizef sz)
	: size(sz), has_current(false), path_painted(false), next_id(0)
{}

String SvgPainter::Number(double x)
{
	return AsString(x);
}

String SvgPainter::NumberQ(double x)
{
	return String("\"") << Number(x) << "\"";
}

String SvgPainter::ColorString(const RGBA& c)
{
	return ColorToHtml(StraightColor(c));
}

String SvgPainter::MatrixString(const Xform2D& m)
{
	return String("matrix(")
	     << Number(m.x.x) << " " << Number(m.y.x) << " "
	     << Number(m.x.y) << " " << Number(m.y.y) << " "
	     << Number(m.t.x) << " " << Number(m.t.y) << ")";
}

void SvgPainter::AppendTransform(String& out) const
{
	const Xform2D& m = state.transform;
	if(m.x.x != 1 || m.x.y != 0 || m.y.x != 0 || m.y.y != 1 || m.t.x != 0 || m.t.y != 0)
		out << " transform=\"" << MatrixString(m) << "\"";
}

void SvgPainter::AppendClip(String& out) const
{
	if(!state.clip.IsEmpty())
		out << " clip-path=\"url(#" << state.clip << ")\"";
}
void SvgPainter::AppendMask(String& out) const
{
	if(state.mask.IsEmpty())
		return;
	if(!mask_stack.IsEmpty() && mask_stack.Top().inherited_mask == state.mask)
		return;
	out << " mask=\"url(#" << state.mask << ")\"";
}

void SvgPainter::AppendOpacity(String& out, const RGBA& color) const
{
	double opacity = state.opacity * color.a / 255.0;
	if(opacity != 1)
		out << " opacity=" << NumberQ(opacity);
}

void SvgPainter::AppendStrokeStyle(String& out) const
{
	static const char *caps[] = { "butt", "square", "round" };
	static const char *joins[] = { "miter", "round", "bevel" };

	out << " stroke-width=" << NumberQ(state.line_width)
	    << " stroke-linecap=\"" << caps[clamp(state.linecap, 0, 2)]
	    << "\" stroke-linejoin=\"" << joins[clamp(state.linejoin - LINEJOIN_MITER, 0, 2)]
	    << "\" stroke-miterlimit=" << NumberQ(state.miter_limit);
	if(!state.dash.IsEmpty()) {
		out << " stroke-dasharray=\"";
		for(int i = 0; i < state.dash.GetCount(); i++) {
			if(i)
				out << " ";
			out << Number(state.dash[i]);
		}
		out << "\"";
		if(state.dash_start != 0)
			out << " stroke-dashoffset=" << NumberQ(-state.dash_start);
	}
}

void SvgPainter::ResetPath()
{
	path.Clear();
	path_parts.Clear();
	has_current = false;
	path_painted = false;
}

void SvgPainter::PreparePath()
{
	if(path_painted)
		ResetPath();
}

void SvgPainter::EnsureCurrent()
{
	PreparePath();
	if(!has_current)
		MoveOp(Pointf(0, 0), false);
}

void SvgPainter::AppendPoint(const Pointf& p)
{
	path << Number(p.x) << " " << Number(p.y);
}

void SvgPainter::EmitPath(const String& fill, const RGBA& color, double width)
{
	if(path.IsEmpty() && path_parts.IsEmpty()) {
		ResetPath();
		return;
	}
	if(fill != "none" && !path_painted)
		CloseOp();

	auto Emit = [&](const String& d) {
		if(d.IsEmpty())
			return;
		body << "<path d=\"" << d << "\" fill=\"" << fill << "\"";
		if(fill != "none") {
			if(fill.Find("url(") >= 0) {
				if(state.opacity != 1)
					body << " opacity=\"" << Number(state.opacity) << "\"";
			}
			else
				AppendOpacity(body, color);
		}
		if(width > 0) {
			body << " stroke=\"" << ColorString(color) << "\"";
			AppendOpacity(body, color);
			AppendStrokeStyle(body);
		}
		else
			body << " stroke=\"none\"";
		if(state.evenodd)
			body << " fill-rule=\"evenodd\"";
		AppendTransform(body);
		AppendClip(body);
		AppendMask(body);
		body << "/>";
	};
	for(const String& part : path_parts)
		Emit(part);
	if(!path.IsEmpty())
		Emit(path);
	path_painted = true;
}

void SvgPainter::EmitStrokePath(const String& stroke, double width)
{
	if((path.IsEmpty() && path_parts.IsEmpty()) || width <= 0) {
		ResetPath();
		return;
	}

	state.line_width = width;
	auto Emit = [&](const String& d) {
		if(d.IsEmpty())
			return;
		body << "<path d=\"" << d << "\" fill=\"none\" stroke=\"" << stroke << "\"";
		if(state.opacity != 1)
			body << " opacity=\"" << Number(state.opacity) << "\"";
		AppendStrokeStyle(body);
		AppendTransform(body);
		AppendClip(body);
		AppendMask(body);
		body << "/>";
	};
	for(const String& part : path_parts)
		Emit(part);
	if(!path.IsEmpty())
		Emit(path);
	path_painted = true;
}

String SvgPainter::MakeGradient(const String& attrs, const RGBA& color1,
                                const RGBA& color2, int style, bool radial)
{
	String id = String("gradient") << AsString(++next_id);

	const char *spread = style == GRADIENT_REPEAT ? "repeat"
	                   : style == GRADIENT_REFLECT ? "reflect" : "pad";

	const char *tag = radial ? "radialGradient" : "linearGradient";
	defs << "<" << tag << " id=\"" << id
	     << "\" gradientUnits=\"userSpaceOnUse\" " << attrs
	     << " spreadMethod=\"" << spread << "\">";

	auto AddStop = [&](double pos, const RGBA& color) {
		defs << "<stop offset=" << NumberQ(pos)
		     << " stop-color=\"" << ColorString(color)
		     << "\" stop-opacity=" << NumberQ(color.a / 255.0) << "/>";
	};
	AddStop(0, color1);
	for(const Stop& stop : state.stops)
		AddStop(stop.pos, stop.color);
	AddStop(1, color2);
	defs << "</" << tag << ">";
	return id;
}

String SvgPainter::MakeImagePattern(const Image& image, const Xform2D& transsrc, dword flags)
{
	String source_path;
	for(const String& part : path_parts)
		source_path << part;
	source_path << path;
	if(source_path.IsEmpty())
		return String();
	int hstyle = flags & 3;
	int vstyle = (flags >> 2) & 3;
	bool finite_h = hstyle <= 1;
	bool finite_v = vstyle <= 1;
	int x0 = 0, x1 = image.GetWidth();
	int y0 = 0, y1 = image.GetHeight();
	bool use_original = hstyle == 2 && vstyle == 2;

	if(!use_original) {
		double det = transsrc.x.x * transsrc.y.y - transsrc.y.x * transsrc.x.y;
		if(det != 0) {
			Xform2D inv = Inverse(transsrc);
			Rectf bounds = GetSVGPathBoundingBox(~source_path);
			Pointf p0 = inv.Transform(Pointf(bounds.left, bounds.top));
			Pointf p1 = inv.Transform(Pointf(bounds.right, bounds.top));
			Pointf p2 = inv.Transform(Pointf(bounds.left, bounds.bottom));
			Pointf p3 = inv.Transform(Pointf(bounds.right, bounds.bottom));
			double minx = min(min(p0.x, p1.x), min(p2.x, p3.x));
			double maxx = max(max(p0.x, p1.x), max(p2.x, p3.x));
			double miny = min(min(p0.y, p1.y), min(p2.y, p3.y));
			double maxy = max(max(p0.y, p1.y), max(p2.y, p3.y));

			use_original = minx >= 1 && miny >= 1 &&
			               maxx <= image.GetWidth() - 1 &&
			               maxy <= image.GetHeight() - 1;
			if(finite_h) {
				x0 = ffloor(minx) - 1;
				x1 = fceil(maxx) + 1;
			}
			if(finite_v) {
				y0 = ffloor(miny) - 1;
				y1 = fceil(maxy) + 1;
			}
		}
	}

	int cx = use_original ? image.GetWidth()
	                      : finite_h ? max(1, x1 - x0)
	                                 : hstyle == 3 ? 2 * image.GetWidth() : image.GetWidth();
	int cy = use_original ? image.GetHeight()
	                      : finite_v ? max(1, y1 - y0)
	                                 : vstyle == 3 ? 2 * image.GetHeight() : image.GetHeight();

	String key = String() << image.GetSerialId() << ':' << MatrixString(transsrc)
	                      << ':' << (flags & (15 | FILL_FAST));
	if(!use_original && finite_h)
		key << ':' << x0 << ':' << x1;
	if(!use_original && finite_v)
		key << ':' << y0 << ':' << y1;
	int i = image_patterns.Find(key);
	if(i >= 0)
		return image_patterns[i];

	Image pattern_image;
	if(use_original)
		pattern_image = image;
	else {
		ImageBuffer tile(cx, cy);
		for(int y = 0; y < cy; y++)
			for(int x = 0; x < cx; x++) {
				bool valid = true;
				auto PixelCoord = [&](int i, int mode, int origin, int count) {
					if(mode == 1)
						return clamp(origin + i, 0, count - 1);
					if(mode == 2)
						return i % count;
					if(mode == 3)
						return i < count ? i : 2 * count - i - 1;
					int p = origin + i;
					if(p < 0 || p >= count)
						valid = false;
					return clamp(p, 0, count - 1);
				};

				int sx = PixelCoord(x, hstyle, x0, image.GetWidth());
				int sy = PixelCoord(y, vstyle, y0, image.GetHeight());
				tile[y][x] = valid ? image[sy][sx] : RGBAZero();
			}
		pattern_image = tile;
	}

	Xform2D pattern_transform = (use_original ? Xform2D::Identity()
	                                         : Xform2D::Translation(x0, y0)) * transsrc;
	String id = String("image-pattern") << AsString(++next_id);
	String src = String("image") << AsString(++next_id);
	WhenImage(src, pattern_image);

	defs << "<pattern id=\"" << id << "\" patternUnits=\"userSpaceOnUse\""
	     << " patternContentUnits=\"userSpaceOnUse\""
	     << " width=" << NumberQ(cx)
	     << " height=" << NumberQ(cy)
	     << " patternTransform=\"" << MatrixString(pattern_transform) << "\">";

	XmlTag image_tag("image");
	image_tag("x", 0)("y", 0)
	         ("width", cx)("height", cy)
	         ("href", src);
	if(flags & FILL_FAST)
		image_tag("image-rendering", "pixelated");
	defs << image_tag.GetBegin() << "</image></pattern>";

	String pattern = String("url(#") << id << ")";
	image_patterns.Add(key, pattern);
	return pattern;
}

void SvgPainter::ClearOp(const RGBA& color)
{
	if(color.a) {
		body << "<rect x=" << NumberQ(0)
		     << " y=" << NumberQ(0)
		     << " width=" << NumberQ(size.cx)
		     << " height=" << NumberQ(size.cy)
		     << " fill=\"" << ColorString(color) << "\"";
		AppendOpacity(body, color);
		body << "/>";
	}
}

void SvgPainter::MoveOp(const Pointf& p, bool rel)
{
	PreparePath();
	Pointf q = rel && has_current ? current + p : p;
	path << "M ";
	AppendPoint(q);
	path << " ";
	current = subpath_start = q;
	quadratic_control = cubic_control = q;
	has_current = true;
}

void SvgPainter::LineOp(const Pointf& p, bool rel)
{
	EnsureCurrent();
	Pointf q = rel ? current + p : p;
	path << "L ";
	AppendPoint(q);
	path << " ";
	current = q;
	quadratic_control = cubic_control = q;
}

void SvgPainter::QuadraticOp(const Pointf& p1, const Pointf& p, bool rel)
{
	EnsureCurrent();
	Pointf c = rel ? current + p1 : p1;
	Pointf q = rel ? current + p : p;
	path << "Q ";
	AppendPoint(c);
	path << " ";
	AppendPoint(q);
	path << " ";
	current = q;
	quadratic_control = c;
	cubic_control = q;
}

void SvgPainter::QuadraticOp(const Pointf& p, bool rel)
{
	EnsureCurrent();
	QuadraticOp(2 * current - quadratic_control, p, rel);
}

void SvgPainter::CubicOp(const Pointf& p1, const Pointf& p2, const Pointf& p, bool rel)
{
	EnsureCurrent();
	Pointf c1 = rel ? current + p1 : p1;
	Pointf c2 = rel ? current + p2 : p2;
	Pointf q = rel ? current + p : p;
	path << "C ";
	AppendPoint(c1);
	path << " ";
	AppendPoint(c2);
	path << " ";
	AppendPoint(q);
	path << " ";
	current = q;
	cubic_control = c2;
	quadratic_control = q;
}

void SvgPainter::CubicOp(const Pointf& p2, const Pointf& p, bool rel)
{
	EnsureCurrent();
	CubicOp(2 * current - cubic_control, p2, p, rel);
}

void SvgPainter::ArcOp(const Pointf& c0, const Pointf& r0, double angle, double sweep, bool rel)
{
	PreparePath();
	Pointf center = rel && has_current ? current + c0 : c0;
	double rx = fabs(r0.x), ry = fabs(r0.y);
	if(rx == 0 || ry == 0) {
		LineOp(center, false);
		return;
	}

	int pieces = max(1, (int)ceil(fabs(sweep) / M_PI));
	double step = sweep / pieces;
	Pointf start(center.x + rx * cos(angle), center.y + ry * sin(angle));
	if(!has_current)
		MoveOp(start, false);
	else if(current != start)
		LineOp(start, false);

	for(int i = 1; i <= pieces; i++) {
		double a = angle + step * i;
		Pointf end(center.x + rx * cos(a), center.y + ry * sin(a));
		path << "A " << Number(rx) << " " << Number(ry) << " 0 "
		     << (fabs(step) > M_PI ? "1 " : "0 ")
		     << (step >= 0 ? "1 " : "0 ");
		AppendPoint(end);
		path << " ";
		current = end;
	}
}

void SvgPainter::SvgArcOp(const Pointf& r, double xangle, bool large, bool sweep,
                          const Pointf& p, bool rel)
{
	EnsureCurrent();
	Pointf q = rel ? current + p : p;
	path << "A " << Number(fabs(r.x)) << " " << Number(fabs(r.y)) << " "
	     << Number(xangle) << (large ? " 1 " : " 0 ")
	     << (sweep ? "1 " : "0 ");
	AppendPoint(q);
	path << " ";
	current = q;
}

void SvgPainter::CloseOp()
{
	PreparePath();
	if(has_current) {
		path << "Z ";
		current = subpath_start;
	}
}

void SvgPainter::DivOp()
{
	CloseOp();
	if(!path.IsEmpty()) {
		path_parts.Add() = pick(path);
		path.Clear();
	}
	has_current = false;
}

void SvgPainter::FillOp(const RGBA& color)
{
	String fill = ColorString(color);
	EmitPath(fill, color);
}

void SvgPainter::FillOp(const Image& image, const Xform2D& transsrc, dword flags)
{
	if(image.GetWidth() == 0 || image.GetHeight() == 0) {
		ResetPath();
		return;
	}
	EmitPath(MakeImagePattern(image, transsrc, flags), RGBAZero());
}

void SvgPainter::FillOp(const Pointf& p1, const RGBA& color1,
                        const Pointf& p2, const RGBA& color2, int style)
{
	String attrs = String("x1=") << NumberQ(p1.x)
	            << " y1=" << NumberQ(p1.y)
	            << " x2=" << NumberQ(p2.x)
	            << " y2=" << NumberQ(p2.y);
	String id = MakeGradient(attrs, color1, color2, style);
	String fill = String("url(#") << id << ")";
	EmitPath(fill, color1);
}

void SvgPainter::FillOp(const Pointf& f, const RGBA& color1,
                        const Pointf& c, double r, const RGBA& color2, int style)
{
	String attrs = String("cx=") << NumberQ(c.x)
	            << " cy=" << NumberQ(c.y)
	            << " r=" << NumberQ(fabs(r))
	            << " fx=" << NumberQ(f.x)
	            << " fy=" << NumberQ(f.y);
	String id = MakeGradient(attrs, color1, color2, style, true);
	String fill = String("url(#") << id << ")";
	EmitPath(fill, color1);
}

void SvgPainter::FillOp(const RGBA& color1, const RGBA& color2,
                        const Xform2D& transsrc, int style)
{
	String attrs = String("x1=") << NumberQ(0)
	            << " y1=" << NumberQ(0)
	            << " x2=" << NumberQ(1)
	            << " y2=" << NumberQ(0)
	            << " gradientTransform=\"" << MatrixString(transsrc) << "\"";
	String id = MakeGradient(attrs, color1, color2, style);
	String fill = String("url(#") << id << ")";
	EmitPath(fill, color1);
}

void SvgPainter::FillOp(const Pointf& f, const RGBA& color1,
                        const RGBA& color2, const Xform2D& transsrc, int style)
{
	String attrs = String("cx=") << NumberQ(0)
	            << " cy=" << NumberQ(0)
	            << " r=" << NumberQ(1)
	            << " fx=" << NumberQ(f.x)
	            << " fy=" << NumberQ(f.y)
	            << " gradientTransform=\"" << MatrixString(transsrc) << "\"";
	String id = MakeGradient(attrs, color1, color2, style, true);
	String fill = String("url(#") << id << ")";
	EmitPath(fill, color1);
}

void SvgPainter::StrokeOp(double width, const RGBA& color)
{
	state.line_width = width;
	if(width > 0)
		EmitPath("none", color, width);
	else
		ResetPath();
}

void SvgPainter::StrokeOp(double width, const Image& image, const Xform2D& transsrc, dword flags)
{
	if(width <= 0 || image.GetWidth() == 0 || image.GetHeight() == 0) {
		ResetPath();
		return;
	}
	EmitStrokePath(MakeImagePattern(image, transsrc, flags), width);
}

void SvgPainter::StrokeOp(double width, const Pointf& p1, const RGBA& color1,
                          const Pointf& p2, const RGBA& color2, int style)
{
	if(width <= 0) {
		ResetPath();
		return;
	}
	String attrs = String("x1=") << NumberQ(p1.x)
	            << " y1=" << NumberQ(p1.y)
	            << " x2=" << NumberQ(p2.x)
	            << " y2=" << NumberQ(p2.y);
	String id = MakeGradient(attrs, color1, color2, style);
	EmitStrokePath(String("url(#") << id << ")", width);
}

void SvgPainter::StrokeOp(double width, const RGBA& color1, const RGBA& color2,
                          const Xform2D& transsrc, int style)
{
	if(width <= 0) {
		ResetPath();
		return;
	}
	String attrs = String("x1=") << NumberQ(0)
	            << " y1=" << NumberQ(0)
	            << " x2=" << NumberQ(1)
	            << " y2=" << NumberQ(0)
	            << " gradientTransform=\"" << MatrixString(transsrc) << "\"";
	String id = MakeGradient(attrs, color1, color2, style);
	EmitStrokePath(String("url(#") << id << ")", width);
}

void SvgPainter::StrokeOp(double width, const Pointf& f, const RGBA& color1,
                          const Pointf& c, double r, const RGBA& color2, int style)
{
	if(width <= 0) {
		ResetPath();
		return;
	}
	String attrs = String("cx=") << NumberQ(c.x)
	            << " cy=" << NumberQ(c.y)
	            << " r=" << NumberQ(fabs(r))
	            << " fx=" << NumberQ(f.x)
	            << " fy=" << NumberQ(f.y);
	String id = MakeGradient(attrs, color1, color2, style, true);
	EmitStrokePath(String("url(#") << id << ")", width);
}

void SvgPainter::StrokeOp(double width, const Pointf& f, const RGBA& color1,
                          const RGBA& color2, const Xform2D& transsrc, int style)
{
	if(width <= 0) {
		ResetPath();
		return;
	}
	String attrs = String("cx=") << NumberQ(0)
	            << " cy=" << NumberQ(0)
	            << " r=" << NumberQ(1)
	            << " fx=" << NumberQ(f.x)
	            << " fy=" << NumberQ(f.y)
	            << " gradientTransform=\"" << MatrixString(transsrc) << "\"";
	String id = MakeGradient(attrs, color1, color2, style, true);
	EmitStrokePath(String("url(#") << id << ")", width);
}
void SvgPainter::ClipOp()
{
	String id = String("clip") << AsString(++next_id);
	defs << "<clipPath id=\"" << id << "\" clipPathUnits=\"userSpaceOnUse\">";
	auto EmitClip = [&](const String& d) {
		if(d.IsEmpty())
			return;
		defs << "<path d=\"" << d << "\"";
		AppendTransform(defs);
		AppendClip(defs);
		if(state.evenodd)
			defs << " clip-rule=\"evenodd\"";
		defs << "/>";
	};
	for(const String& part : path_parts)
		EmitClip(part);
	EmitClip(path);
	defs << "</clipPath>";
	state.clip = id;
	path_painted = true;
}

void SvgPainter::CharacterOp(const Pointf& p, int ch, Font fnt)
{
	PaintCharacter(*this, p, ch, fnt);
}

void SvgPainter::ColorStopOp(double pos, const RGBA& color)
{
	Stop& stop = state.stops.Add();
	stop.pos = minmax(pos, 0.0, 1.0);
	stop.color = color;
}

void SvgPainter::ClearStopsOp()
{
	state.stops.Clear();
}

void SvgPainter::OpacityOp(double o)
{
	state.opacity *= o;
}

void SvgPainter::LineCapOp(int linecap)
{
	state.linecap = linecap;
}

void SvgPainter::LineJoinOp(int linejoin)
{
	state.linejoin = linejoin;
}

void SvgPainter::MiterLimitOp(double l)
{
	state.miter_limit = l;
}

void SvgPainter::EvenOddOp(bool evenodd)
{
	state.evenodd = evenodd;
}

void SvgPainter::DashOp(const Vector<double>& dash, double start)
{
	state.dash = clone(dash);
	state.dash_start = start;
}

void SvgPainter::InvertOp(bool)
{}

void SvgPainter::ImageFilterOp(int)
{}

void SvgPainter::TransformOp(const Xform2D& m)
{
	state.transform = m * state.transform;
}

void SvgPainter::BeginOp()
{
	stack.Add(state);
	body << "<g>";
}

void SvgPainter::EndOp()
{
	if(stack.IsEmpty())
		return;

	if(!mask_stack.IsEmpty() && stack.GetCount() == mask_stack.Top().depth) {
		body << "</g>";
		state = stack.Top();
		stack.Drop();

		MaskCapture& capture = mask_stack.Top();
		if(!capture.inherited_mask.IsEmpty())
			body << "</g>";

		String content = pick(body);
		String id = capture.id;
		String previous_body = pick(capture.body);
		mask_stack.Drop();

		defs << "<mask id=\"" << id << "\""
		     << " maskUnits=\"userSpaceOnUse\""
		     << " maskContentUnits=\"userSpaceOnUse\""
		     << " mask-type=\"luminance\""
		     << " x=" << NumberQ(0) << " y=" << NumberQ(0)
		     << " width=" << NumberQ(size.cx)
		     << " height=" << NumberQ(size.cy) << ">"
		     << content << "</mask>";

		body = pick(previous_body);
		state.mask = id;
		return;
	}

	body << "</g>";
	state = stack.Top();
	stack.Drop();
}

void SvgPainter::BeginMaskOp()
{
	MaskCapture& capture = mask_stack.Add();
	capture.id = String("mask") << AsString(++next_id);
	capture.body = pick(body);
	capture.inherited_mask = state.mask;
	body.Clear();

	if(!capture.inherited_mask.IsEmpty())
		body << "<g mask=\"url(#" << capture.inherited_mask << ")\">";
	BeginOp();
	capture.depth = stack.GetCount();
}

void SvgPainter::BeginOnPathOp(double q, bool absolute)
{
	if(!path.IsEmpty() || !path_parts.IsEmpty()) {
		if((onpath_path.IsEmpty() && onpath_parts.IsEmpty()) || !path_painted) {
			onpath_path = path;
			onpath_parts = clone(path_parts);
		}
	}

	String d;
	for(const String& part : onpath_parts)
		d << part;
	d << onpath_path;
	if(d.IsEmpty())
		return;

	struct Segment : Moveable<Segment> {
		Pointf a, b;
		double len;
	};
	Vector<Segment> segments;
	double path_length = 0;
	auto AddLine = [&](Pointf a, Pointf b) {
		double len = Distance(a, b);
		if(len > 1e-9) {
			Segment& s = segments.Add();
			s.a = a;
			s.b = b;
			s.len = len;
			path_length += len;
		}
	};

	const char *s = ~d;
	Pointf current(0, 0), subpath_start(0, 0);
	bool has_current = false;
	auto SkipSpace = [&] {
		while(*s && (isspace((byte)*s) || *s == ','))
			s++;
	};
	auto ReadNumber = [&]() {
		SkipSpace();
		char *end;
		double value = strtod(s, &end);
		if(end == s) {
			s += strlen(s);
			return 0.0;
		}
		s = end;
		return value;
	};
	auto ReadPoint = [&] {
		double x = ReadNumber();
		double y = ReadNumber();
		return Pointf(x, y);
	};
	auto AddQuadratic = [&](Pointf p0, Pointf p1, Pointf p2) {
		Pointf prev = p0;
		for(int i = 1; i <= 24; i++) {
			double t = i / 24.0, u = 1 - t;
			Pointf p = u * u * p0 + 2 * u * t * p1 + t * t * p2;
			AddLine(prev, p);
			prev = p;
		}
	};
	auto AddCubic = [&](Pointf p0, Pointf p1, Pointf p2, Pointf p3) {
		Pointf prev = p0;
		for(int i = 1; i <= 32; i++) {
			double t = i / 32.0, u = 1 - t;
			Pointf p = u * u * u * p0 + 3 * u * u * t * p1
			         + 3 * u * t * t * p2 + t * t * t * p3;
			AddLine(prev, p);
			prev = p;
		}
	};

	while(*s) {
		SkipSpace();
		if(!*s)
			break;
		char cmd = *s++;
		switch(cmd) {
		case 'M':
			current = ReadPoint();
			subpath_start = current;
			has_current = true;
			break;
		case 'L': {
			Pointf p = ReadPoint();
			if(has_current)
				AddLine(current, p);
			current = p;
			break;
		}
		case 'Q': {
			Pointf c = ReadPoint();
			Pointf p = ReadPoint();
			if(has_current)
				AddQuadratic(current, c, p);
			current = p;
			break;
		}
		case 'C': {
			Pointf c1 = ReadPoint();
			Pointf c2 = ReadPoint();
			Pointf p = ReadPoint();
			if(has_current)
				AddCubic(current, c1, c2, p);
			current = p;
			break;
		}
		case 'A': {
			double rx = fabs(ReadNumber());
			double ry = fabs(ReadNumber());
			double rotation = ReadNumber() * M_PI / 180;
			bool large = ReadNumber() != 0;
			bool sweep = ReadNumber() != 0;
			Pointf end = ReadPoint();
			if(!has_current || rx == 0 || ry == 0) {
				if(has_current)
					AddLine(current, end);
				current = end;
				break;
			}

			double cp = cos(rotation), sp = sin(rotation);
			double dx = (current.x - end.x) / 2;
			double dy = (current.y - end.y) / 2;
			double xp = cp * dx + sp * dy;
			double yp = -sp * dx + cp * dy;
			double scale = xp * xp / (rx * rx) + yp * yp / (ry * ry);
			if(scale > 1) {
				scale = sqrt(scale);
				rx *= scale;
				ry *= scale;
			}
			double den = rx * rx * yp * yp + ry * ry * xp * xp;
			double num = max(0.0, rx * rx * ry * ry - den);
			double factor = den == 0 ? 0 : sqrt(num / den);
			if(large == sweep)
				factor = -factor;
			double cxp = factor * rx * yp / ry;
			double cyp = -factor * ry * xp / rx;
			Pointf center(cp * cxp - sp * cyp + (current.x + end.x) / 2,
			              sp * cxp + cp * cyp + (current.y + end.y) / 2);
			Pointf u((xp - cxp) / rx, (yp - cyp) / ry);
			Pointf v((-xp - cxp) / rx, (-yp - cyp) / ry);
			double a0 = atan2(u.y, u.x);
			double da = atan2(u.x * v.y - u.y * v.x, u.x * v.x + u.y * v.y);
			if(!sweep && da > 0)
				da -= 2 * M_PI;
			if(sweep && da < 0)
				da += 2 * M_PI;
			Pointf prev = current;
			int count = max(4, (int)ceil(fabs(da) * 8));
			for(int i = 1; i <= count; i++) {
				double a = a0 + da * i / count;
				Pointf p(center.x + cp * rx * cos(a) - sp * ry * sin(a),
				         center.y + sp * rx * cos(a) + cp * ry * sin(a));
				AddLine(prev, p);
				prev = p;
			}
			current = end;
			break;
		}
		case 'Z':
			if(has_current) {
				AddLine(current, subpath_start);
				current = subpath_start;
			}
			break;
		default:
			s += strlen(s);
			break;
		}
	}

	if(segments.IsEmpty() || path_length <= 0)
		return;

	double distance = absolute ? q : q * path_length;
	int index = 0;
	double t = 0;
	if(distance < 0)
		t = distance / segments[0].len;
	else
		for(; index < segments.GetCount(); index++) {
			const Segment& seg = segments[index];
			if(distance <= seg.len || index == segments.GetCount() - 1) {
				t = distance / seg.len;
				break;
			}
			distance -= seg.len;
		}

	const Segment& seg = segments[index];
	Pointf pos = seg.a + (seg.b - seg.a) * t;
	Pointf tangent = seg.b - seg.a;

	Xform2D original = state.transform;
	BeginOp();
	state.transform = Xform2D::Rotation(Bearing(tangent))
	                * Xform2D::Translation(pos.x, pos.y) * original;
	ResetPath();
}

String SvgPainter::GetResult() const
{
	String out = String("<svg xmlns=\"http://www.w3.org/2000/svg\" width=")
	           << NumberQ(size.cx)
	           << " height=" << NumberQ(size.cy)
	           << " viewBox=\"0 0 " << Number(size.cx)
	           << " " << Number(size.cy) << "\">";
	if(!defs.IsEmpty())
		out << "<defs>" << defs << "</defs>";
	out << body << "</svg>";
	return out;
}

}
