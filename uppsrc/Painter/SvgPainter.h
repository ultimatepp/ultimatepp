#ifndef _Painter_SvgPainter_h_
#define _Painter_SvgPainter_h_

#include "Painter.h"

namespace Upp {

class SvgPainter : public Painter {
	struct Stop {
		double pos;
		RGBA color;
	};

	struct State : Moveable<State> {
		Xform2D transform;
		double opacity;
		double line_width;
		double miter_limit;
		int linecap;
		int linejoin;
		bool evenodd;
		String clip;
		String mask;
		Vector<double> dash;
		double dash_start;
		Vector<Stop> stops;

		State();
		State(const State& s);
		State& operator=(const State& s);
	};

	Sizef        size;
	String       body;
	String       defs;
	VectorMap<String, String> image_patterns;
	struct MaskCapture : Moveable<MaskCapture> {
		int    depth;
		String id;
		String body;
		String inherited_mask;
	};
	Vector<MaskCapture> mask_stack;
	String       path;
	Vector<String> path_parts;
	String       onpath_path;
	Vector<String> onpath_parts;
	Vector<State> stack;
	State        state;
	Pointf       current;
	Pointf       subpath_start;
	Pointf       quadratic_control;
	Pointf       cubic_control;
	bool         has_current;
	bool         path_painted;
	int          next_id;

	static String Number(double x);
	static String NumberQ(double x);
	static String ColorString(const RGBA& color);
	static String MatrixString(const Xform2D& m);

	void AppendTransform(String& out) const;
	void AppendClip(String& out) const;
	void AppendMask(String& out) const;
	void AppendStrokeStyle(String& out) const;
	void AppendOpacity(String& out, const RGBA& color) const;
	void ResetPath();
	void PreparePath();
	void EnsureCurrent();
	void AppendPoint(const Pointf& p);
	void EmitPath(const String& fill, const RGBA& color, double width = 0);
	void EmitStrokePath(const String& stroke, double width);
	String MakeGradient(const String& attrs, const RGBA& color1,
	                    const RGBA& color2, int style, bool radial = false);
	String MakeImagePattern(const Image& image, const Xform2D& transsrc, dword flags);

protected:
	virtual void ClearOp(const RGBA& color) override;

	virtual void MoveOp(const Pointf& p, bool rel) override;
	virtual void LineOp(const Pointf& p, bool rel) override;
	virtual void QuadraticOp(const Pointf& p1, const Pointf& p, bool rel) override;
	virtual void QuadraticOp(const Pointf& p, bool rel) override;
	virtual void CubicOp(const Pointf& p1, const Pointf& p2, const Pointf& p, bool rel) override;
	virtual void CubicOp(const Pointf& p2, const Pointf& p, bool rel) override;
	virtual void ArcOp(const Pointf& c, const Pointf& r, double angle, double sweep, bool rel) override;
	virtual void SvgArcOp(const Pointf& r, double xangle, bool large, bool sweep,
	                      const Pointf& p, bool rel) override;
	virtual void CloseOp() override;
	virtual void DivOp() override;

	virtual void FillOp(const RGBA& color) override;
	virtual void FillOp(const Image& image, const Xform2D& transsrc, dword flags) override;
	virtual void FillOp(const Pointf& p1, const RGBA& color1,
	                    const Pointf& p2, const RGBA& color2, int style) override;
	virtual void FillOp(const Pointf& f, const RGBA& color1,
	                    const Pointf& c, double r, const RGBA& color2, int style) override;
	virtual void FillOp(const RGBA& color1, const RGBA& color2,
	                    const Xform2D& transsrc, int style) override;
	virtual void FillOp(const Pointf& f, const RGBA& color1, const RGBA& color2,
	                    const Xform2D& transsrc, int style) override;

	virtual void StrokeOp(double width, const RGBA& color) override;
	virtual void StrokeOp(double width, const Image& image, const Xform2D& transsrc,
	                      dword flags) override;
	virtual void StrokeOp(double width, const Pointf& p1, const RGBA& color1,
	                      const Pointf& p2, const RGBA& color2, int style) override;
	virtual void StrokeOp(double width, const RGBA& color1, const RGBA& color2,
	                      const Xform2D& transsrc, int style) override;
	virtual void StrokeOp(double width, const Pointf& f, const RGBA& color1,
	                      const Pointf& c, double r, const RGBA& color2, int style) override;
	virtual void StrokeOp(double width, const Pointf& f, const RGBA& color1,
	                      const RGBA& color2, const Xform2D& transsrc, int style) override;

	virtual void ClipOp() override;
	virtual void CharacterOp(const Pointf& p, int ch, Font fnt) override;

	virtual void ColorStopOp(double pos, const RGBA& color) override;
	virtual void ClearStopsOp() override;
	virtual void OpacityOp(double o) override;
	virtual void LineCapOp(int linecap) override;
	virtual void LineJoinOp(int linejoin) override;
	virtual void MiterLimitOp(double l) override;
	virtual void EvenOddOp(bool evenodd) override;
	virtual void DashOp(const Vector<double>& dash, double start) override;
	virtual void InvertOp(bool invert) override;
	virtual void ImageFilterOp(int filter) override;
	virtual void TransformOp(const Xform2D& m) override;

	virtual void BeginOp() override;
	virtual void EndOp() override;
	virtual void BeginMaskOp() override;
	virtual void BeginOnPathOp(double q, bool absolute) override;

public:
	SvgPainter(Sizef size);
	SvgPainter(double cx, double cy) : SvgPainter(Sizef(cx, cy)) {}
	
	Event<String&, const Image&> WhenImage;

	String GetResult() const;
	operator String() const { return GetResult(); }
};

}

#endif
