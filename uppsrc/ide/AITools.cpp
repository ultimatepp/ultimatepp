#include "ide.h"

#define LDUMP(x)
#define LLOG(x)

void Ide::AI(const String& instructions, const String& prompt, const String& prev_id, Progress& pi)
{
	AI_Start(instructions, prompt, prev_id);

	while(!AI_DoMore())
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
}

String Ide::GetAISummaries()
{
	String summaries;
	const Workspace& wspc = GetIdeWorkspace();
	for(int i = 0; i < wspc.GetCount(); i++)
		summaries << LoadFile(SourcePath(wspc[i], "summary.ai"));
	return summaries;
}

void Ide::AISummary()
{
	SummaryAIDlg dlg;

	if(!dlg.ExecuteOK())
		return;

	const Workspace& wspc = GetIdeWorkspace();
	
	String instructions = general_instructions + R"(
		Provide a short summary of ⚡HEADER - about 200 characters.
		Do not hesitate to check other files (implementation files, @includes,
		check the map for candidates) to improve your summary. If ⚡HEADER is missing,
		do nothing. Do not repeat the header name in the summary."
	)";
		
	Progress pi("Initializing");
		
	AI(instructions, GetAIFileMap(), Null, pi);
	
	String base_id = ai_responseId;

	for(int i = 0; i < dlg.list.GetCount(); i++) {
		if(ai_error.GetCount())
			break;
		if(dlg.list.Get(i, 0)) {
			int ii = dlg.list.Get(i, 6);
			String n = wspc[ii];
			const Package& pkg = wspc.GetPackage(ii);
			
			String summary;
			
			for(int i = 0; i < pkg.GetCount(); i++) {
				String hdr = n + "/" + pkg.file[i];
				if(GetFileExt(hdr) == ".h") {
					pi.SetText(hdr);
					for(int retry = 0; retry < 3; retry++) {
						AI(instructions, "\n⚡HEADER " + hdr, base_id, pi);
						if(IsNull(ai_error))
							break;
					}
					if(ai_result.GetCount())
						summary << hdr << ": " << ai_result << "\n";
				}
			}
			String npath = SourcePath(~dlg.list.Get(i, 1), "ai/summary.ai.txt");
			RealizeDirectory(npath);
			Upp::SaveFile(npath, summary);
		}
	}
	if(ai_error.GetCount()) {
		Exclamation("\1" + ai_error);
		return;
	}
}
