#include "IconDes.h"
#include <ide/ide.h>
#include <Painter/Painter.h>

void IconDes::GenerateAIImage()
{
	if(!IsCurrent())
		return;

	Ide *ide = TheIde();
	if(!ide)
		return;

	if(ide->ai_working) {
		Exclamation("An AI request is already running.");
		return;
	}

	int provider = ide->ai_state.model_provider;
	if((provider == CHATGPT && ide->chatgpt_key.IsEmpty()) ||
	   (provider == GEMINI && ide->gemini_key.IsEmpty())) {
		Exclamation("Configure an AI API key in Setup / AI first.");
		return;
	}

	struct PromptDlg : TopWindow {
		DocEdit prompt;
		Button  execute;
		Button  close;

		PromptDlg()
		{
			Title("AI image generation");
			Sizeable().Zoomable();
			Add(prompt.HSizePosZ(8, 8).VSizePosZ(8, 40));
			Add(execute.RightPosZ(96, 80).BottomPosZ(8, 24));
			Add(close.RightPosZ(8, 80).BottomPosZ(8, 24));
			execute.SetLabel("Execute");
			close.SetLabel("Close");
			close << [this] { Close(); };

			Size sz = Zsz(640, 320);
			Rect r = GetWorkArea();
			SetRect(r.left + (r.GetSize().cx - sz.cx) / 2,
			        r.top + (r.GetSize().cy - sz.cy) / 2, sz.cx, sz.cy);
		}
	} dlg;

	String instructions =
		"Create one self-contained SVG image for the user's description. "
		"Return only the complete SVG document, with no Markdown or explanation. "
		"Use the requested width, height, and matching viewBox. "
		"Use SVG vector shapes and inline styling only; do not use scripts, external resources, or raster images. "
		"The canvas background must be transparent. Do not add a background or backdrop, "
		"including a canvas-sized rectangle. Leave all unused areas transparent. "
		"Add a background only if the user explicitly requests one.";

	dlg.execute << [&] {
		String description = ~dlg.prompt;
		if(TrimBoth(description).IsEmpty()) {
			Exclamation("Enter an image description first.");
			return;
		}

		int slot_key = ilist.GetKey();
		Size sz = Current().image.GetSize();
		if(sz.cx <= 0 || sz.cy <= 0) {
			Exclamation("The current image has no canvas.");
			return;
		}

		String prompt;
		prompt << "Canvas size: " << sz.cx << " x " << sz.cy
		       << " pixels. Use viewBox=\"0 0 " << sz.cx << " " << sz.cy
		       << "\". Create this image:\n" << description;

		Progress pi("Generating image with AI");
		ide->AI(instructions, prompt, Null, pi);

		if(pi.Canceled())
			return;
		if(ide->ai_error.GetCount()) {
			Exclamation(ide->ai_error);
			return;
		}
		if(!IsCurrent() || ilist.GetKey() != slot_key ||
		   Current().image.GetSize() != sz) {
			Exclamation("The current image changed while AI generation was running.");
			return;
		}

		String svg = TrimBoth(ide->ai_result);
		if(svg.StartsWith("```")) {
			int eol = svg.Find('\n');
			if(eol < 0) {
				Exclamation("The AI response did not contain an SVG document.");
				return;
			}
			svg = svg.Mid(eol + 1);
		}
		int fence = svg.Find("\n```");
		if(fence >= 0)
			svg.Trim(fence);
		svg = TrimBoth(svg);

		if(!IsSVG(~svg)) {
			Exclamation("The AI response is not a valid SVG document.");
			return;
		}

		CancelSelect();
		SaveUndo();
		ImageBuffer ib(sz);
		BufferPainter painter(ib);
		painter.Clear(RGBAZero());
		Rectf bounds = GetSVGBoundingBox(~svg);
		if(!IsNull(bounds)) {
			painter.Translate((sz.cx - bounds.GetWidth()) / 2 - bounds.left,
			                  (sz.cy - bounds.GetHeight()) / 2 - bounds.top);
			RenderSVG(painter, ~svg, Black());
		}
		painter.Finish();
		Current().image = ib;
		Reset();
	};

	dlg.Execute();
}
