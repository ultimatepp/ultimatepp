#include "ide.h"

#define LDUMP(x)
#define LLOG(x)

void Ide::AI(const String& instructions, const String& prompt, const String& prev_id, Progress& pi)
{
	AI_Start(instructions, prompt, prev_id);
	while(!AI_DoMore(instructions))
		if(pi.StepCanceled())
			ai_stop = true;
}

struct SummaryAIDlg : WithSummaryAILayout<TopWindow> {
	SummaryAIDlg();
};

SummaryAIDlg::SummaryAIDlg()
{
	CtrlLayoutOKCancel(*this, "AI summary generator");
	
	list.AddColumn("").With([](One<Ctrl>& ctrl) { // 0
		ctrl.Create<Option>().NoWantFocus();
	});
	list.AddColumn("Package"); // 1
	auto fmt = [](const Value& v)->Value {
		Time t = v;
		return IsNull(t) ? Null :
			   Format("%02.2d-%02.2d-%02.2d %02.2d`:%02.2d`:%02.2d",
	                  t.year, t.month, t.day, t.hour, t.minute, t.second);
	};
	list.AddColumn("Package date").ConvertBy(fmt); // 2
	list.AddColumn("Package size"); // 3
	list.AddColumn("Summary date").ConvertBy(fmt); // 4
	list.AddColumn("Summary size"); // 5
	list.AddIndex(); // 6
	list.ColumnWidths("29 180 117 83 117 83");

	const Workspace& wspc = GetIdeWorkspace();
	for(int i = 0; i < wspc.GetCount(); i++) {
		int ii = wspc.use_order[i];
		const Package& pk = wspc.GetPackage(ii);
		String n = wspc[ii];
		Time ltm = Null;
		int64 len = 0;
		for(int i = 0; i < pk.GetCount(); i++) {
			String path = SourcePath(n, pk.file[i]);
			if(GetFileExt(path) != ".ai" && FileExists(path)) {
				FindFile ff(path);
				if(ff) {
					ltm = max(Nvl(ltm, Time::Low()), Time(ff.GetLastWriteTime()));
					len += ff.GetLength();
				}
			}
		}
		String spath = SourcePath(n, "ai/summary.ai.txt");
		int64 l = GetFileLength(spath);
		list.Add(false, n, ltm, AttrText(FormatFileSize(len)).Right(), FileGetTime(spath),
		         AttrText(l >= 0 ? FormatFileSize(l) : String()).Right(),
		         ii);
	}
	
	all << [&] {
		bool set = false;
		for(int i = 0; i < list.GetCount(); i++)
			if(!(bool)list.Get(i, 0))
				set = true;
		for(int i = 0; i < list.GetCount(); i++)
			list.Set(i, 0, set);
	};
	
	date << [this] {
		for(int i = 0; i < list.GetCount(); i++)
			if((Time)list.Get(i, 2) > (Time)list.Get(i, 4))
				list.Set(i, 0, true);
	};
	
	missing << [this] {
		for(int i = 0; i < list.GetCount(); i++) {
			String s = ~list.Get(i, 5);
			if(IsNull(s) || s == "0 B")
				list.Set(i, 0, true);
		}
	};
}

bool IsHeaderFileAI(const String& path)
{
	String ext = ToLower(GetFileExt(path));
	if(findarg(ext, ".h", ".hh", ".hpp", ".hxx") >= 0)
		return true;
	if(ext.GetCount())
		return false;

	String text = LoadFile(path);

	for(const char *marker : { "#pragma once", "#ifndef", "#if !defined", "#define",
	                           "class ", "struct ", "enum ", "namespace ",
	                           "typedef ", "using ", "extern ", "template " })
		if(text.Find(marker) >= 0)
			return true;
	return false;
}

void Ide::AISummary()
{
	SummaryAIDlg dlg;

	if(!dlg.ExecuteOK())
		return;

	const Workspace& wspc = GetIdeWorkspace();

	if(!ai_pane.GetParent())
		AIPane();

	AINew();
	
	ai_splitter.Zoom(1);
	
	String instructions = R"(
		You receive a *MAP OF SOURCE FILES* with C++ names contained - this is not the task, only resource to accomplish it.
		You recieve a *HEADER SUMMARIES* - this is not the task, only resource to accomplish it.

		Provide a short summary of ⚡HEADER - about 200 characters.
		Do not hesitate to check other files (implementation files, includes,
		check the map for candidates) to improve your summary. If ⚡HEADER is missing,
		do nothing. Do not repeat the header name in the summary.

		If the source lines needed for the task are not present in the conversation, your entire next reply must be:
		⚡GET file
	
		Replace file with the exact path from the map.
		Emit exactly one raw, unformatted line: no indentation, quotation marks, Markdown, explanation, apology, or second command.
		End the turn there. Do not say “I’ll check the file”; emit the command.
	)";
		
	Progress pi("Initializing");
	
	String base_id;

	for(int i = 0; i < dlg.list.GetCount(); i++) {
		if(ai_error.GetCount())
			break;

		String prev_id = base_id;
	
		if(dlg.list.Get(i, 0)) {
			int ii = dlg.list.Get(i, 6);
			String n = wspc[ii];
			const Package& pkg = wspc.GetPackage(ii);
			
			String npath = SourcePath(~dlg.list.Get(i, 1), "ai/summary.ai.txt");
			String summary;
			Index<String> done;
			if(dlg.resume) {
				FileIn in(npath);
				while(!in.IsEof()) {
					String l = in.GetLine();
					if(l.StartsWith("🏷"))
						continue;
					summary << l << '\n';
					int q = l.Find(':');
					if(q >= 0)
						done.FindAdd(TrimBoth(l.Mid(0, q)));
				}
			}

			for(int i = 0; i < pkg.GetCount(); i++) {
				String hdr = n + "/" + pkg.file[i];
				if(done.Find(hdr) < 0 && IsHeaderFileAI(SourcePath(n, pkg.file[i])) /*GetFileExt(hdr) == ".h"*/) {
					AILog("Processing " + hdr);
					for(int retry = 0; retry < 10; retry++) {
						if(IsNull(base_id)) {
							Progress pi("Initializing");
							AI(instructions, GetAIFileMap(), Null, pi);
							prev_id = base_id = ai_responseId;
						}
						if(IsNull(base_id))
							break;
						pi.SetText(hdr);
						AI(instructions, "\n⚡HEADER " + hdr, prev_id, pi);
						if(IsNull(ai_error) || pi.Canceled())
							break;
						AILog(ai_error);
						for(int n = 0; n < 100; n++) {
							pi.SetText("Waiting for retry");
							ProcessEvents();
							if(pi.Canceled())
								break;
							Sleep(50);
						}
					}
					if(ai_error.GetCount())
						break;
					if(ai_result.GetCount())
						summary << hdr << ": " << ai_result << "\n";
					int total_tokens = ai_input_tokens + ai_cached_tokens + ai_output_tokens + ai_thought_tokens;
					AILog(String() << "context tokens: " << total_tokens);
					if(total_tokens < 700000)
						prev_id = ai_responseId; // just continue, should improve caching
					else {
						AILog("context restarted");
						prev_id = base_id; // restore
					}
				}
				RealizePath(npath);
				SaveChangedFile(npath, summary);
			}
		}
	}w

	if(ai_error.GetCount()) {
		Exclamation("\1" + ai_error);
		return;
	}
	else
		PromptOK("Summaries finished without error.");
	ai_splitter.NoZoom();
	AINew();
}
