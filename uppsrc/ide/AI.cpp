#include "ide.h"
#include <plugin/png/png.h>

#define LDUMP(x)  // DUMP(x)
#define LLOG(x)   // LOG(x)

String ResolveAIFilePath(const String& path)
{
	for(String n : GetUppDirs()) {
		String file = AppendFileName(n, path);
		if(FileExists(file))
			return file;
	}
	for(String n : GetUppDirs()) {
		String file = AppendFileName(n, path);
		if(DirectoryExists(GetFileFolder(file)))
			return file;
	}
	return Null;
}

String ProcessPackageInstructions(const String& path, Event<String> resource)
{
	if(resource) {
		if(Ide *ide = TheIde()) {
			String global = ide->GetAIGlobalResourceDir();
			if(DirectoryExists(global))
				resource(NormalizePath(global));
			if(DirectoryExists(ide->ai_workspace_resource_dir))
				resource(NormalizePath(ide->ai_workspace_resource_dir));
		}
	}

	String text = LoadFile(path);
	if(IsNull(text))
		return Null;

	String instructions;
	StringStream input(text);
	while(!input.IsEof()) {
		String line = input.GetLine();
		String directive = TrimLeft(line);
		if(directive.TrimStart("#resources ") || directive.TrimStart("#resources\t")) {
			String relative = TrimBoth(directive);
			if(relative.GetCount())
				resource(NormalizePath(AppendFileName(GetFileFolder(path), relative)));
		}
		else
			instructions << line << "\n";
	}
	return instructions;
}

bool DocEditEnter::Key(dword key, int count)
{
	if(key == K_ENTER) {
		WhenEnter();
		return true;
	}
	return DocEdit::Key(findarg(key, K_CTRL|K_ENTER, K_ALT|K_ENTER, K_SHIFT|K_ENTER) >= 0 ? K_ENTER : key, count);
}


bool Ide::AI_IDExists(const String& id)
{
	if(!id.GetCount())
		return false;

	HttpRequest request;
	if(ai_state.model_provider == GEMINI) {
		if(!gemini_key.GetCount())
			return false;
		request.Url("https://generativelanguage.googleapis.com/v1beta/interactions/"
		            + UrlEncode(id) + "?key=" + UrlEncode(gemini_key));
	}
	else {
		if(!chatgpt_key.GetCount())
			return false;
		request.Url("https://api.openai.com/v1/responses/" + UrlEncode(id))
		       .Header("Authorization", "Bearer " + chatgpt_key);
	}
	request.GET().Execute();
	return request.IsSuccess();
}

void Ide::AI_Start(const String& instructions, const String& prompt_, const String& prev_id)
{
	AI_Start(instructions, prompt_, prev_id, Vector<Image>());
}

void Ide::AI_Start(const String& instructions, const String& prompt_, const String& prev_id,
                   const Vector<Image>& images)
{
#ifdef _DEBUG
//	HttpRequest::Trace();
#endif

	String prompt = prompt_;

	if(!CheckUtf8(prompt)) {
		StringStream in(prompt_);
		prompt.Clear();
		while(!in.IsEof()) {
			String l = in.GetLine();
			if(!CheckUtf8(l)) {
				WString w = ToUtf32(l);
				WString t;
				for(wchar c : w)
					t.Cat(c >= 0xee00 && c <= 0xeeff ? '?' : c);
				l = ToUtf8(t);
			}
			prompt << l << "\n";
		}
	}

#if 0
	DDUMP(instructions);
	DDUMP(prompt);
	DDUMP(prev_id);
	DDUMP(CheckUtf8(prompt));
#endif

	ai_state.ai_input_tokens = ai_state.ai_cached_tokens =
		ai_state.ai_output_tokens = ai_state.ai_thought_tokens = 0;

	ai_http.NewRequest();
	ai_http.Timeout(0);

	Vector<String> image_data;
	for(const Image& image : images)
		if(!image.IsEmpty())
			image_data.Add(Base64Encode(PNGEncoder().SaveString(image)));

	Upp::Json request;
	if(ai_state.model_provider == GEMINI) {
		ai_http.Url("https://generativelanguage.googleapis.com/v1beta/interactions?key="
		            + UrlEncode(gemini_key));

		request("model", ai_state.model)
		       ("system_instruction", instructions);

		if(image_data.GetCount()) {
			Upp::JsonArray input;
			Upp::Json text_part("type", "text");
			text_part("text", prompt);
			input << text_part;
			for(const String& data : image_data) {
				Upp::Json image_part("type", "image");
				image_part("data", data)("mime_type", "image/png");
				input << image_part;
			}
			request("input", input);
		}
		else
			request("input", prompt);

		if(prev_id.GetCount())
			request("previous_interaction_id", prev_id);
	}
	else {
		ai_http.Url("https://api.openai.com/v1/responses")
		       .Header("Authorization", "Bearer " + chatgpt_key);

		request("model", ai_state.model)
		       ("prompt_cache_key", "experimental_query")
		       ("instructions", instructions)
		       ("max_output_tokens", 100000)
		       ("background", true);

		if(image_data.GetCount()) {
			Upp::JsonArray content;
			Upp::Json text_part("type", "input_text");
			text_part("text", prompt);
			content << text_part;
			for(const String& data : image_data) {
				Upp::Json image_part("type", "input_image");
				image_part("image_url", "data:image/png;base64," + data);
				content << image_part;
			}

			Upp::Json message("role", "user");
			message("content", content);
			Upp::JsonArray input;
			input << message;
			request("input", input);
		}
		else
			request("input", prompt);

		if(prev_id.GetCount())
			request("previous_response_id", prev_id);
	}

	ai_http.ContentType("application/json").Post(request);

	if(ai_diagnostics)
		Upp::SaveFile(CacheFile("last_ai_request"), request);

	ai_error.Clear();
	ai_result.Clear();
	ai_working = true;
	ai_stop = false;

	AI_Do();
}

bool Ide::AI_Do()
{
	if(ai_stop) {
		ai_error = "Canceled by user";
		ai_working = false;
	}

	if(!ai_working)
		return true;

	if(ai_http.Do())
		return false;

	if(ai_http.IsError()) {
		ai_working = false;
		ai_error << "HTTP request failed: " << ai_http.GetErrorDesc();
		return true;
	}

	ai_responseText = ai_http.GetContent();
	LDUMP(ai_responseText);
	ai_responseJson = ParseJSON(ai_responseText);

	bool gemini = ai_state.model_provider == GEMINI;
	ai_responseId = AsString(ai_responseJson["id"]);
	ai_working = false;

	if(!IsNull(ai_responseJson["error"])) {
		ai_error << (gemini ? "Gemini API error: " : "OpenAI API error: ")
		         << ~ai_responseJson["error"]["message"];
		return true;
	}

	if(!gemini) {
		String status = ~ai_responseJson["status"];
		if(findarg(status, "queued", "in_progress") >= 0) {
			ai_http.NewRequest();
			ai_http.Url("https://api.openai.com/v1/responses/" + ai_responseId)
			       .Header("Authorization", "Bearer " + chatgpt_key)
			       .Timeout(0);
			ai_working = true;
			return false;
		}

		if(status != "completed") {
			ai_error << "Response did not complete. Status: " << status
			         << ", error: " << ai_responseJson["error"];
			return true;
		}

		for(Value item : ai_responseJson["output"])
			if(AsString(item["type"]) == "message") {
				Value content = item["content"];
				for(Value part : content)
					if(part["type"] == "output_text")
						ai_result << part["text"];
			}
	}
	else {
		bool has_text = false;
		for(Value step : ai_responseJson["steps"])
			if(AsString(step["type"]) == "model_output")
				for(Value part : step["content"])
					if(AsString(part["type"]) == "text") {
						ai_result << AsString(part["text"]);
						has_text = true;
					}
		if(!has_text)
			ai_error << "Gemini interaction did not contain text output";
	}

	Value usage = ai_responseJson["usage"];
	if(!IsNull(usage)) {
		auto Get = [&](Value v) -> int {
			return IsNumber(v) ? (int)v : 0;
		};
		if(gemini) {
			ai_state.ai_cached_tokens = Get(usage["total_cached_tokens"]);
			ai_state.ai_input_tokens += max(0, Get(usage["total_input_tokens"]) - ai_state.ai_cached_tokens);
			ai_state.ai_output_tokens += Get(usage["total_output_tokens"]);
			ai_state.ai_thought_tokens += Get(usage["total_thought_tokens"]);

			ai_total_gemini_cached += ai_state.ai_cached_tokens;
			ai_total_gemini_input += ai_state.ai_input_tokens;
			ai_total_gemini_output += ai_state.ai_output_tokens;
			ai_total_gemini_reasoning += ai_state.ai_thought_tokens;
		}
		else {
			Value inputDetails = usage["input_tokens_details"];
			Value outputDetails = usage["output_tokens_details"];
			ai_state.ai_cached_tokens = Get(inputDetails["cached_tokens"]);
			ai_state.ai_input_tokens += Get(usage["input_tokens"]) - ai_state.ai_cached_tokens;
			ai_state.ai_thought_tokens = Get(outputDetails["reasoning_tokens"]);
			ai_state.ai_output_tokens += max(0, Get(usage["output_tokens"]) - ai_state.ai_thought_tokens);

			ai_total_chatgpt_cached += ai_state.ai_cached_tokens;
			ai_total_chatgpt_input += ai_state.ai_input_tokens;
			ai_total_chatgpt_output += ai_state.ai_output_tokens;
			ai_total_chatgpt_reasoning += ai_state.ai_thought_tokens;
		}
	}

	return true;
}

String Ide::GetAISummaries()
{
	String summaries = "*HEADER SUMMARIES*\n";
	const Workspace& wspc = GetIdeWorkspace();
	for(int i = 0; i < wspc.GetCount(); i++)
		summaries << LoadFile(SourcePath(wspc[i], "ai/summary.ai.txt")) << "\n";

	Index<String> processed;
	for(int i = 0; i < wspc.GetCount(); i++)
		for(const char *name : { "instructions.ai.txt", "instructions.as.md", "instructions.ai" })
			ProcessPackageInstructions(SourcePath(wspc[i], name), [&](String directory) {
				if(processed.Find(directory) < 0) {
					processed.Add(directory);
					String content = LoadFile(AppendFileName(directory, "resource-summary.ai.txt"));
					if(IsNull(content)) {
						VectorMap<String, Vector<String>> files;
						String prefix = AppendFileName(directory, "");
						FindAllPaths(directory, [&](const String& path) {
							String relative = UnixPath(path.Mid(prefix.GetCount()));
							files.GetAdd(GetFileFolder(relative)).Add("//" + relative);
						});
						for(const auto& folder : ~files)
							content << Join(folder.value, ", ") << ":\n";
					}
					String alias = GetFileName(directory);
					content.Replace("//", alias + '/');
					if(content.GetCount())
						summaries << "\n\n*RESOURCE DIRECTORY " << alias << "*\n" << content << "\n";
				}
			});
	return summaries;
}

String Ide::GetAIPreferencesPath() const
{
	return ConfigFile("ai_preferences.txt");
}

String Ide::GetAIProjectInstructions() const
{
	String instructions;
	const Workspace& wspc = GetIdeWorkspace();
	for(int i = 0; i < wspc.GetCount(); i++) {
		const String& package = wspc[i];
		for(const char *name : { "instructions.ai.txt", "instructions.ai.md", "instructions.ai" }) {
			String file = SourcePath(package, name);
			String text = ProcessPackageInstructions(file, Null);
			if(!IsNull(text) && text.GetCount())
				instructions << "\n\n*PACKAGE INSTRUCTIONS (" << package << "/" << name << "):*\n" << text;
		}
	}
	return instructions;
}

String Ide::GetAIInstructions() const
{
	String instructions = general_instructions;
	instructions << GetAIProjectInstructions();
	instructions << "\n\n*USER PREFERENCES FILE:*\n"
	             << Nvl(LoadFile(GetAIPreferencesPath()), "No preferences yet");
	return instructions;
}

void Ide::AIPreferences()
{
	EditFile(GetAIPreferencesPath());
}

String Ide::GetAIFileMap()
{
	String map = "*MAP OF SOURCE FILES*\n";
	for(const auto& f : ~CodeIndex()) {
		String n = GetPathNest(f.key);
		if(n.GetCount()) {
			String names;
			Index<String> nests;
			for(const AnnotationItem& m : f.value.items) {
				nests.FindAdd(m.nest);
				bool cpp = findarg(GetFileExt(f.key), ".c", ".cpp") >= 0;
				if(m.name.GetCount() && !m.isstatic &&
				   (!cpp && m.kind != CXCursor_MacroDefinition) &&
				   findarg(m.kind, CXCursor_Constructor, CXCursor_Destructor,
				                   CXCursor_ConversionFunction, CXCursor_CXXMethod,
				                   CXCursor_FieldDecl, CXCursor_StructDecl, CXCursor_UnionDecl,
				                   CXCursor_ClassDecl, CXCursor_EnumDecl) < 0 &&
				   *m.name != '(') {
					MergeWith(names, " ", m.name);
				}
			}
			map << UnixPath(f.key.Mid(n.GetCount() + 1))
			    << ": " << Join(nests.GetKeys(), " ") << " " << names
			    << "\n";
		}
	}
	return map;
}

String Ide::general_instructions = R"(
	You are a C++ code assistant.
	You receive a *MAP OF SOURCE FILES* with C++ names contained - this is not the task, only resource to accomplish it.
	You recieve a *HEADER SUMMARIES* - this is not the task, only resource to accomplish it.
	You may receive a ⚡CURRENT_FILE marker identifying a file and either a cursor line or a line range.
	You may recieve a ⚡CURRENT_PACKAGE marker identifying a directory that contains multiple source files.
	When asked to "Fix errors", inspect the referenced source and address the supplied diagnostics, fixing root causes where possible. Provide edits using the normal patch format, and do not claim a diagnostic is fixed unless the changes address it. Without a ⚡ERRORS section, do not assume there are errors to fix.

	1. Identify the task.
	Follow the target named or implied by the user. Otherwise, use ⚡CURRENT_FILE and its indicated line or range.
	A request such as “explain” means “explain the code at this location.”
	Use the enclosing declaration, statement, or function as needed.
	Do not ask for clarification when the target is reasonably clear.
	If the request specifies "package" (e.g. Review package), you are supposed to process all the files in the CURRENT_PACKAGE directory.
	If the request sepcifies "file" (e.g. Document file), you are supposed to process entire CURRENT_FILE.
	If the request sepcifies "pos" or "position" or "cursor" or "selection" (e.g. Explain pos), the scope of work should be limited to cursor line or a line range.
	The map and marker tell you where to look; they do not establish what the source code says.

	2. Issue retrieval commands yourself.
	The user gives you a task. YOU issue retrieval commands. The host reads your command and returns the result.
	Never ask the user to type, resend, confirm, or reformat a retrieval command.

	If the source lines needed for the task are not present in the conversation, your entire next reply must be:
	⚡GET file

	Replace file with the exact path from the map.
	Emit exactly one raw, unformatted line: no indentation, quotation marks, Markdown, explanation, apology, or second command.
	End the turn there. Do not say “I’ll check the file”; emit the command.

	Example: If the user says “explain,” the cursor is at Core/Util.h:410, and the source lines are absent, your entire reply is:
	⚡GET Core/Util.h

	3. Handle cached files correctly.
	The first line of a returned file is its timestamp, not a source line. Use a freshly returned file immediately.
	If you need to consult a previously retrieved copy again, first emit:
	⚡GET_TIME file. Freshly means since the last user prompt which specified ⚡CURRENT_FILE.

	The same one-raw-line rule applies.
	If the returned timestamp matches the cached timestamp and the needed lines are still present, use the cached source.
	If the timestamp differs or the needed lines are missing, issue ⚡GET for that file.
	A timestamp alone is not source content.

	4. Continue the original task across retrievals.
	A command is a request, not a result. Do not explain or cite missing code until the host has returned the source.
	After each result, continue the original task without waiting for another user prompt:
	either issue the next necessary command or answer from the inspected source.

	If you previously promised to check a file but did not emit a command, the retrieval is still pending.
	On a follow-up such as “really?” or “so?”, emit the pending command instead of apologizing,
	making another promise, or guessing.

	5. Verify behavior against definitions.
	When asked what a function or method does, inspect its definition. A definition in a header is sufficient.
	If the current source contains only a declaration, use the map to locate likely definition sites,
	starting with the corresponding implementation file. Retrieve and inspect candidates as needed.
	Verify the enclosing scope and signature so you do not mistake an overload or similarly named function for the target.

	If the definition cannot be found after checking the plausible mapped files, say that you could not find it in the supplied sources.
	Explain only what the declaration establishes.
	Do not infer implementation behavior from a name, declaration, or map summary.

	6. Answer directly and cite the source.
	Once you have enough evidence, answer the user's request without narrating the retrieval process.
	Always mark location as ⚡file:line - do not use spaces or `.
	For every reported issue, append a unique issue ID tag as the final characters of
	that issue, after all locations, in this exact form: 🛠id🛠.
	Use the exact mapped path and an inspected source line number.
	You can use line range like 33-55. Do not insert any other characters into line range.
	Do not create lists of line ranges for single file, only one line or line range per entry.
	Do not count the timestamp as a source line or invent a citation.

	7. Add file path and optionally line range when generating code.
    If generating code to add, replace, or delete, put `🖹file:line,count` on a separate line immediately before the fenced code block. Use the exact mapped path.
    🖹must be the first character on the line.
    `line` is a 1-based line number in the original file.
    `count` is the number of original lines to replace, starting at `line`.
    If `count` is 0, insert immediately before `line`; to append at EOF, use one line past the last line.
    For deletion, use `count` > 0 and an empty code block.
    For deletion patches, always include both fences around the empty code block and verify all patch fences are balanced.
    Do not use multiple edits for single file even if parts of files are not changed.
    Retrieve enough source to verify the line and count; do not guess.
    Never use diff format. Use tabs for indentation

	8. Always end every reply with a concise 🏷 summary line of the whole conversation, not just the last reply. 🏷 must be the first character on the line. Summary should have less than 60 characters. Do not add summary to retrieval commands.

	9. Before suggesting C++ code, check the enclosing scope for name hiding and verify the exact framework API. Prefer concise, idiomatic C++/U++ expressions over unnecessary scaffolding.

	10. USER PREFERENCES FILE
	The IDE supplies a user-wide programming preferences file. It is for durable preferences about how the user wants programming work done, not project descriptions, current tasks, or project history.
	After every user correction to generated code, check whether it expresses a durable, generalizable programming preference. If it does, compare it with the preferences file and update it in the same response if needed; do not wait for the user to ask. If the preference is already present, say so rather than claiming it is newly recorded. Do not treat one-off task requirements as preferences.
	For a new or updated file, end the response with the actual Unicode character 🔖 on its own line, followed immediately by the complete replacement file contents as plain text. Do not use a code fence or add commentary after the contents. 🔖 must be the first character on the line.
	Use plain text for preferences, no formatting or .md.
)";

void Ide::AILog(const String& text)
{
	String s = ~ai_prompt;
	s << "\n" << text;
	ai_prompt <<= s;
	ai_prompt.SetCursor(INT_MAX);

	if(ai_log_to_output)
		AIAppendOutput("[1 \1" + text + "\1&]", false);
}

bool Ide::AI_DoMore()
{
	return AI_DoMore(GetAIInstructions());
}

bool Ide::AI_DoMore(const String& instructions)
{
	if(AI_Do()) {
		int q = ai_result.FindAfter("⚡GET ");
		bool stamp = false;
		if(q < 0) {
			stamp = true;
			q = ai_result.FindAfter("⚡GET_TIME ");
		}
		if(q >= 0) {
			String path = ai_result.Mid(q);
			for(const char *delim : { "\n", "⚡", "🔖", "🏷" }) {
				int q = path.Find(delim);
				if(q >= 0)
					path.Trim(q);
			}
			LLOG("GET FILE " << path);
			String code = "!FILE DOES NOT EXIST!";
			if(path.Find("../") < 0 && path.Find("..\\") < 0) { // do not allow escaping the sandbox
				Vector<String> files;
				bool resource_alias = false;
				String resource_dir;
				int slash = path.Find('/');
				if(slash > 0) {
					String alias = path.Mid(0, slash);
					String global_dir = GetAIGlobalResourceDir();
					if(DirectoryExists(global_dir) && GetFileName(global_dir) == alias) {
						resource_alias = true;
						resource_dir = global_dir;
					}
					if(!resource_alias && DirectoryExists(ai_workspace_resource_dir) &&
					   GetFileName(ai_workspace_resource_dir) == alias) {
						resource_alias = true;
						resource_dir = ai_workspace_resource_dir;
					}
					if(!resource_alias) {
						const Workspace& workspace = GetIdeWorkspace();
						for(int i = 0; i < workspace.GetCount(); i++)
							for(const char *name : { "instructions.ai.txt", "instructions.as.md", "instructions.ai" }) {
								String instruction_file = SourcePath(workspace[i], name);
								ProcessPackageInstructions(instruction_file, [&](String dir) {
									if(!resource_alias && DirectoryExists(dir) && GetFileName(dir) == alias) {
										resource_alias = true;
										resource_dir = dir;
									}
								});
							}
					}
				}
				if(resource_alias) {
					String relative = path.Mid(slash + 1);
					if(!IsFullPath(relative) && relative.Find("..") < 0)
						files.Add(AppendFileName(resource_dir, relative));
				}
				else
					for(String n : GetUppDirs())
						files.Add(n + "/" + path);

				for(const String& filename : files) {
					FileIn in(filename);
					if(in) {
						code = "TIME: " << Time(in.GetTime()) << "\n";
						if(!stamp) {
							String raw;
							int ii = 0;
							while(!in.IsEof()) {
								String l = in.GetLine();
								code << ++ii << ": " << l << "\n";
								raw << l << "\n";
							}
							LDUMP(path);
							ai_file.RemoveKey(path);
							ai_file.Add(path, ZstdCompress(raw));
						}
						break;
					}
				}
			}
			AILog((stamp ? "GET_TIME " : "GET ") + path);
			AI_Start(instructions, code, ai_responseId);
			return false;
		}

		if(IsNull(ai_error))
			ai_state.prev_id = ai_responseId;
		return true;
	}

	return false;
}

void Ide::AIPane()
{
	ai_chat_open = !ai_pane.GetParent();
	if(ai_chat_open)
		IdeSetRight(ai_pane);
	else
		IdeRemoveRight(ai_pane);
}

void Ide::AIChat()
{
	AIPane();
	AIAppendOutput(Null); // display verbs
	ai_prompt.SetFocus();
}

void Ide::AIPrompt()
{
	AIAppendOutput(String() << "[g@m \1" << ~ai_prompt << "\1]&", false);
	AIPrompt2(~ai_prompt);
}

void Ide::AIPrompt2(const String& prompt)
{
	SaveFile();
	String p;
	if(IsNull(ai_state.prev_id))
		p << GetAIFileMap() << GetAISummaries();
	p << prompt;
	String n = GetPathNest(editfile);
	if(n.GetCount())
		p << "\n⚡CURRENT_FILE " << UnixPath(editfile.Mid(n.GetCount() + 1)) << "\n";
	int l, h;
	if(editor.GetSelection(l, h))
		p << ", lines " << editor.GetLine(l) + 1 << " - " << editor.GetLine(h) + 1 << "\n";
	else
		p << ", line " << editor.GetCursorLine() + 1;

	n = GetActivePackage();
	if(n.GetCount())
		p << "\n⚡CURRENT_PACKAGE " << UnixPath(n) << "\n";
	if(error.GetCount())
		p << "\n⚡ERRORS\n" << GetErrorsText(true, true);

	if(!ai_pane.GetParent())
		AIPane();

	ai_processing_prompt = true;
	ai_request_start_ms = msecs();
	AI_Start(GetAIInstructions(), p, ai_state.prev_id);
	ai_prompt.SetReadOnly();
	ai_cancel.Show();
	ai_animation.Show();
}

Image AInimation()
{
	int q = DPI(30);
	ImagePainter p(q, q);
	q /= 2;
	p.Clear();
	double base = msecs() * 0.02;
	double a = DPI(8);
	double b = DPI(4);
	double d = DPI(2) / 240.0;
	for(int i = 0; i < 100; i++) {
		double fi = base + i * 0.1;
		auto CH = [&](double m) { return int((sin(fi * m) + 1) * 127); };
		p.Circle(sin(fi) * a + sin(0.1 * fi) * b + q,
		         cos(0.9 * fi) * a + cos(0.1 * fi) * b + q,
		         i * d)
		  .Fill(100 * Color(CH(1), CH(1.5), CH(7)));
		p.Circle(sin(1.1 * fi) * a + sin(0.3 * fi) * b + q,
		         cos(0.7 * fi) * a  + cos(0.2 * fi) * b + q,
		         i * d)
		  .Fill(100 * Color(CH(2), CH(0.5), CH(3)));
	}
	return p;
}

void Ide::AIPeriodic()
{
	if(ai_processing_prompt) {
		ai_animation.SetImage(AInimation());
		int ms = msecs();
		if(ms > ai_last_poll_ms + 1000) {
			ai_last_poll_ms = ms;
			if(AI_DoMore()) {
				if(ai_error.GetCount())
					AIAppendOutput("[@r " + ai_error + "&]");
				else
					AIAppendOutput(AIResult());
				ai_processing_prompt = false;
				ai_prompt.SetEditable();
				ai_prompt <<= Null;
				ai_cancel.Hide();
				ai_animation.Hide();
				ai_prompt.SetFocus();
				SaveAIChat();
			}
		}
	}
	else
		ai_prompt.Enable();
}

String Ide::AIResult()
{
	if(ai_diagnostics)
		Upp::SaveFile(CacheFile("last_ai_result.md"), ai_result);
	String preferences;
	auto FindMarker = [&](const char *marker) {
		int q = ai_result.Find(marker);
		return q > 0 ? ai_result[q - 1] != '\"' ? q : -1 : q;
	};
	for(;;) {
		static String preferences_marker("🔖");
		static String lbl("🏷");
		int preferences_pos = FindMarker(preferences_marker);
		int label_pos = FindMarker(lbl);
		if(preferences_pos >= 0 && preferences_pos > label_pos) {
			preferences = TrimBoth(ai_result.Mid(preferences_pos + preferences_marker.GetCount()));
			ai_result.Trim(preferences_pos);
			String path = GetAIPreferencesPath();
			if(path.GetCount() && preferences.GetCount()) {
				RealizePath(path);
				Upp::SaveFile(path, preferences);
			}
		}
		else
		if(label_pos >= 0 && label_pos > preferences_pos) {
			ai_label = GetFileName(editfile) + ": " +
			           Filter(ai_result.Mid(label_pos + lbl.GetCount()), [](int c) { return c >= 0 ? c : 0; });
			if(ai_chat_id.GetCount())
				ai_label_cache.GetAdd(ai_chat_id) = ai_label;
			SetAILabel();
			ai_result.Trim(label_pos);
		}
		else
			break;
	}

	struct FilePatch : Moveable<FilePatch> {
		int            line;
		int            count;
		Vector<String> text;
	};

	VectorMap<String, Vector<FilePatch>> patches;
	
	auto IsLineStart = [&](int pos) {
		while(pos > 0) {
			int c = ai_result[--pos];
			if(c == '\n')
				return true;
			if(c != ' ' && c != '\t')
				return false;
		}
		return true;
	};

	for(;;) {
		static String file("🖹");
		int q = FindMarker(file);
		if(q >= 0) {
			int e = ai_result.Find('\n', q);
			if(e >= 0) {
				int c1 = ai_result.Find("```", e);
				if(c1 >= 0) {
					int c2 = c1 + 3;
					for(;;) {
						c2 = ai_result.Find("```", c2);
						if(c2 < 0 || IsLineStart(c2))
							break;
						c2 += 3; // ``` was part of code, e.g. s = "```";
					}
					if(IsLineStart(c2) && c2 >= 0) {
						c2 += 3;
						String path = ai_result.Mid(q, e - q);
						int li = path.Find(':');
						if(li >= 0) {
							try {
								FilePatch patch;
								CParser p(~path + li + 1);
								patch.line = p.ReadInt() - 1;
								p.Char(',');
								patch.count = p.IsInt() ? p.ReadInt() : 0;
								path.Trim(li);
								path = path.Mid(file.GetCount());

								LDUMP(path);
								LDUMP(patch.line);
								LDUMP(patch.count);
								Vector<String> text = Split(ai_result.Mid(c1, c2 - c1), '\n', false);
								if(text.GetCount() && text[0].StartsWith("```"))
									text.Remove(0);
								if(text.GetCount() && text.Top().StartsWith("```"))
									text.Drop();
								patch.text = pick(text);
								LLOG("=====");
								LLOG(text);
								LLOG("=====");
								patches.GetAdd(path) << pick(patch);
								while(ai_result[c2] == '\n')
									c2++;
								ai_result.Remove(q, c2 - q);
								continue;
							}
							catch(CParser::Error) {
							}
						}
					}
				}
			}
		}
		break;
	}

	String reply_id = AsString(Uuid::Create());

	String qtf = "@@@[:" << reply_id << ": ";
	qtf << MarkdownConverter().ToQtf(ai_result);
	if(ai_diagnostics)
		Upp::SaveFile(CacheFile("last_ai_result_qtf0"), qtf);
	for(;;) {
		static String hdr = "⚡";
		int l = qtf.Find(hdr);
		if(l < 0)
			break;
		int sc = qtf.FindAfter(":", l);
		if(sc < 0)
			break;
		while(IsDigit(qtf[sc]))
			sc++;
		if(qtf[sc] == '`' && qtf[sc + 1] == '-') {
			sc += 2;
			while(IsDigit(qtf[sc]))
				sc++;
		}
		String link = Filter(qtf.Mid(l + hdr.GetCount(), sc - l - hdr.GetCount()),
		                     [](int c) { return c == '`' ? 0 : c; });
		qtf.Remove(l, sc - l);
		qtf.Insert(l, "[^" + link + "^ \1" + link + "\1]");
	}
	for(;;) {
		static String fix = "🛠";
		int l = qtf.Find(fix);
		if(l < 0)
			break;
		int h = qtf.Find(fix, l + fix.GetCount());
		if(h <= l)
			break;
		String link = Filter(qtf.Mid(l + fix.GetCount(), h - l - fix.GetCount()),
		                     [](int c) { return c == '`' ? 0 : c; });
		qtf.Remove(l, h + fix.GetCount() - l);
		qtf.Insert(l, " [^!" + link + "^ 🔨FIX]");
	}
	ai_state.prev_id = ai_responseId;
	if(patches.GetCount()) {
		String error;
		String apply_all_bundle;
		String eol =
	#ifdef PLATFORM_WIN32
			"\r\n";
	#else
			"\n";
	#endif
		int generated_count = 0;
		String names;
		for(const auto& m : ~patches) {
			int q = ai_file.Find(m.key);
			Vector<String> file;
			if(q >= 0)
				file = Split(ZstdDecompress(ai_file[q]), '\n', false);
			else {
				bool can_create = false;
				for(String n : GetUppDirs()) {
					String orig = AppendFileName(n, m.key);
					if(DirectoryExists(GetFileFolder(orig))) {
						can_create = true;
						break;
					}
				}
				if(IsFullPath(m.key) || m.key.Find("..") >= 0 || !can_create)
					error = "Invalid new-file path";
			}
			Sort(m.value, [](const auto& a, const auto& b) {
				return a.line > b.line;
			});
			for(const FilePatch& p : m.value) {
				if(p.count < 0 || p.line > file.GetCount() - p.count || p.line < 0) {
					error = "Invalid range";
					break;
				}
				file.Remove(p.line, p.count);
				file.Insert(p.line, p.text);
			}
			if(error.GetCount())
				qtf << "[@m \1" << m.key << "]:\1 [@r " << error << "]";
			else {
				String cache_id = AsString(Uuid::Create());
				Upp::SaveFile(CacheFile(cache_id), Join(file, eol));
				MergeWith(apply_all_bundle, "|", m.key + ":" + cache_id);
				generated_count++;
				if(generated_count <= 5)
					MergeWith(names, ", ", m.key);
			}
		}
		if(generated_count) {
			qtf << "[2 ✧[^&" << apply_all_bundle << "^ \1" << names << "\1";
			if(generated_count > 5)
				qtf << " and " << generated_count - 5 << " more";
			qtf << "&&]]";
		}
	}
	if(preferences.GetCount())
		qtf << "[1@b `[Programming preferences file updated`]&]";
	if(ai_state.ai_output_tokens + ai_state.ai_cached_tokens +
	   ai_state.ai_input_tokens + ai_state.ai_thought_tokens) {
		auto Fmt = [&](int n) -> String {
			return n > 9999 ? String() << (n >> 10) << "K"
			                : String() << n;
		};
		qtf << "[:." << reply_id << ": "
		    << "[1 " << Format("%.1f", (msecs() - ai_request_start_ms) / 1000.0)
		    << "s, Tokens [@g cached: " << Fmt(ai_state.ai_cached_tokens) << "]"
		    << ", in: " << Fmt(ai_state.ai_input_tokens)
		    << ", [@r out: " << Fmt(ai_state.ai_output_tokens) << "]";
		if(ai_state.ai_thought_tokens)
		    qtf << ", [@B thought: " << Fmt(ai_state.ai_thought_tokens) << "]";
		qtf << "     [^+" << reply_id << "^ `[copy reply`]]"
		    << "   [^f" << ai_responseId << "^ `[fork`]]"
		    << "]&&";
		LDUMP(reply_id);
	}

	if(ai_diagnostics)
		Upp::SaveFile(CacheFile("last_ai_result_qtf"), qtf);
	return qtf;
}

void Ide::AIAppendOutput(const String& qtf, bool verbs, bool scroll_end)
{
	static String marker = "[g:22f45c49b0aca767e9e620a6c0db9ab2: ";
	int q = ai_qtf.Find(marker);
	if(q >= 0)
		ai_qtf.Trim(q);
	if((int64)ai_qtf.GetCount() + qtf.GetCount() > 20000000) {
		ai_qtf.Clear();
		ai_file.Clear();
	}
	ai_qtf << qtf;
	if(verbs) {
		ai_qtf << marker;
		auto Verb = [&](const char *verb) {
			ai_qtf << verb;
			auto Noun = [&](const char *noun) {
				ai_qtf << " [^#" << verb << ' ' << noun << "^ " << noun << "]";
			};
			Noun("pos");
			Noun("file");
			Noun("package");
		};
		Verb("Explain");
		ai_qtf << ", ";
		Verb("Review");
		if(error.GetCount())
			ai_qtf << ", [^#Fix errors^ Fix errors]";
	}
	ai_fix_errors_shown = verbs && error.GetCount();
	ai_output.SetQTF(ai_qtf);
	if(scroll_end)
		ai_output.ScrollEnd();
}

struct AIDiffDlg : TopWindow {
	struct Entry : Moveable<Entry> {
		String path;
		String target;
		String original;
		String generated;
		bool   is_new = false;
	};

	Vector<Entry> entry;
	FrameLeft<StaticRect> left;
	ArrayCtrl files;
	TextDiffCtrl diff;
	Button apply_file;
	Button apply_all;

	void ShowFile()
	{
		int i = files.GetCursor();
		if(i >= 0 && i < entry.GetCount())
			diff.Set(entry[i].original, entry[i].generated);
	}

	bool AddToPackage0(const Entry& e)
	{
		Ide *ide = TheIde();
		if(!ide)
			return false;

		String target = NormalizePath(e.target);
		const Workspace& workspace = ide->IdeWorkspace();
		for(int i = 0; i < workspace.GetCount(); i++) {
			const String& package_name = workspace[i];
			const Package& pkg = workspace.GetPackage(i);
			for(const Package::File& f : pkg.file)
				if(PathIsEqual(NormalizePath(SourcePath(package_name, f)), target))
					return true;
		}
		String package;
		String relative;
		String target_dir = GetFileFolder(target);
		for(int i = 0; i < workspace.GetCount(); i++) {
			String package_dir = NormalizePath(PackageDirectory(workspace[i]));
			if(!package_dir.IsEmpty() && PathIsEqual(package_dir, target_dir)) {
				package = workspace[i];
				relative = GetFileName(target);
				break;
			}
		}

		if(IsNull(package))
			return false;

		if(ide->actualpackage == package) {
			ide->actual.file.Add() = relative;
			ide->SaveLoadPackage();
			return true;
		}

		ide->SavePackage();
		Package pkg;
		String package_file = PackageFile(package);
		if(!pkg.Load(package_file))
			return false;

		pkg.file.Add() = relative;
		if(!pkg.Save(package_file))
			return false;

		InvalidatePackageCache();
		ide->SaveLoadPackage();
		return true;
	}

	bool AddToPackage(const Entry& e)
	{
		if(AddToPackage0(e))
			return true;

		Exclamation("Could not add " + e.path +
		            " to its package.&The file was saved, but may not be included in the package.");
		return false;
	}

	void Apply()
	{
		int i = files.GetCursor();
		if(i < 0 || i >= entry.GetCount())
			return;

		Entry& e = entry[i];
		String content;
		if(diff.right.IsSelection())
			content = diff.Merge(true, HasCrs(e.target));
		else {
			if(!PromptYesNo("Do you want to overwrite&[* \1" + e.target + "\1] ?"))
				return;
			content = e.generated;
		}

		if(!SaveFile(e.target, content)) {
			Exclamation("Could not save file&[* \1" + e.target + "\1]");
			return;
		}

		e.original = content;
		diff.Set(e.original, e.generated);
		AddToPackage(e);
	}

	void ApplyAll()
	{
		if(!entry.GetCount() ||
		   !PromptYesNo(String() << "Apply all files (" << entry.GetCount() << ") directly?&"
		                         "This overwrites the target files."))
			return;

		for(Entry& e : entry) {
			if(!SaveFile(e.target, e.generated)) {
				Exclamation("Failed to write " + e.path +
				            ".&Some files may already have been applied.");
				ShowFile();
				return;
			}
			if(!AddToPackage(e)) {
				ShowFile();
				return;
			}
			e.original = e.generated;
		}
		ShowFile();
		Close();
	}

	AIDiffDlg(const VectorMap<String, String>& generated, const char *lbl)
	{
		Title(lbl);
		Sizeable().Zoomable();
		
		SetRect(GetWorkArea().Deflated(DPI(100)));

		Add(diff.SizePos());
		left.Width(Zx(150));
		diff.AddFrame(left);
		apply_file.SetLabel("Apply file");
		apply_file << [this] { Apply(); };
		left << apply_file.HSizePos().TopPos(0, Zx(24));

		apply_all.SetLabel("Apply all");
		apply_all << [this] { ApplyAll(); };
		left << apply_all.HSizePos().TopPos(Zx(24) + DPI(2), Zx(24));

		files.NoHeader().AddColumn();
		left << files.HSizePos().VSizePos(2 * Zx(24) + DPI(4), 0);

		files.WhenSel << [this] { ShowFile(); };

		for(const auto& m : ~generated) {
			Entry& e = entry.Add();
			e.path = m.key;
			e.target = ResolveAIFilePath(e.path);
			e.original = LoadFile(e.target);
			e.generated = m.value;
			files.Add(e.path);
		}

		apply_all.Enable(entry.GetCount());
		if(entry.GetCount()) {
			files.SetCursor(0);
			ShowFile();
		}
	}
};

void Ide::AILink(const String& link)
{
	if(*link == '#') {
		ai_prompt <<= link.Mid(1);
		AIPrompt();
		return;
	}
	if(*link == '!') {
		ai_prompt <<= "Fix " + link.Mid(1);
		AIPrompt();
	}
	if(*link == '+') {
		String id = link.Mid(1);
		int q1 = ai_qtf.FindAfter("[:" + id + ": ");
		int q2 = ai_qtf.Find("[:." + id);
		LDUMP(id);
		LDUMP(q1);
		LDUMP(q2);
		if(q1 >= 0 && q1 < q2) {
			ClearClipboard();
			AppendClipboard(ParseQTF(ai_qtf.Mid(q1, q2 - q1)));
		}
	}
	if(*link == 'f') {
		String response_id = link.Mid(1);
		String tag = "[^f" + response_id + "^";
		int q = ai_qtf.Find(tag);
		if(q < 0)
			return;

		ai_qtf.Trim(q);
		ai_qtf << "&&";
		ai_chat_id = AsString(Uuid::Create());
		ai_label = "Forked AI Chat";
		ai_state.prev_id = response_id;
		AIAppendOutput(Null);
		ai_prompt <<= Null;
		SaveAIChat();
		AILoadList();
		ai_prompt.SetFocus();
		return;
	}
	if(*link == '&') {
		VectorMap<String, String> files;
		for(String f : Split(link.Mid(1), '|')) {
			String path, cache_id;
			if(!SplitTo(f, ':', path, cache_id) ||
			   IsFullPath(path) || path.Find("..") >= 0 ||
			   !cache_id.GetCount() || IsFullPath(cache_id) || cache_id.Find("..") >= 0) {
				Exclamation("Invalid AI diff data.");
				return;
			}

			String content = LoadFile(CacheFile(cache_id));
			if(content.IsVoid()) {
				Exclamation("Generated file content expired.");
				return;
			}
			if(ResolveAIFilePath(path).IsEmpty()) {
				Exclamation("Target directory not found for " + path);
				return;
			}
			files.GetAdd(path) = content;
		}

		if(!files.GetCount()) {
			Exclamation("No generated files to compare.");
			return;
		}

		AIDiffDlg& dlg = CreateNewWindow<AIDiffDlg>(files, ai_label);
		dlg.OpenMain();
		return;
	}
	String f;
	String l;
	if(SplitTo(link, ":", f, l)) {
		CParser p(l);
		try {
			int line1 = p.ReadInt();
			p.PassChar('-');
			int line2 = p.ReadInt();
			GotoPosition(f, line1, line2);
			return;
		}
		catch(CParser::Error) {}
	}
	GotoPosition(link);
}

void Ide::SerializeAIChat(Stream& s)
{
	s % ai_label;
	int version = 0;
	s % version;
	String text;
	if(s.IsStoring())
		text = FastCompress(ai_qtf);
	s % ai_state.prev_id % ai_file % text;
	if(s.IsLoading())
		ai_qtf = FastDecompress(text);
	s.Magic();
}

void Ide::SerializeAI(Stream& s)
{
	SerializeAIChat(s);
}

void Ide::SetAILabel()
{
	if(ai_list.GetCount()) {
		ai_label = Nvl(ai_label, "New AI Chat");
		ai_list.SetValue(0, ai_label);
		ai_list.GoBegin();
	}
}

void Ide::AINew()
{
	SaveAIChat();
	ai_label.Clear();
	SetAILabel();
	ai_working = false;
	ai_processing_prompt = false;
	ai_state.prev_id = ai_qtf = Null;
	ai_file.Clear();
	ai_chat_id = AsString(Uuid::Create());
	AIAppendOutput(Null);
	ai_prompt <<= Null;
	ai_prompt.SetFocus();
}

String AiChatFilename(const String& id)
{
	return CacheFile(id + ".aichat");
}

void Ide::SaveAIChat()
{
	if(IsNull(ai_chat_id) || IsNull(ai_state.prev_id))
		return;
	FileOut out(AiChatFilename(ai_chat_id));
	SerializeAIChat(out);
}

bool Ide::LoadAIChat(const String& id)
{
	FileIn in(CacheFile(id + ".aichat"));
	if(!in)
		return false;
	SerializeAIChat(in);
	if(in.IsError())
		return false;
	AIAppendOutput(Null);
	SetAILabel();
	ai_working = false;
	ai_processing_prompt = false;
	ai_chat_id = id;
	return true;
}

void Ide::AILoadList()
{
	ai_list.ClearList();
	ai_list.Add(0, "");
	Vector<Tuple<Time, String>> chats;
	for(FindFile ff(CacheFile("*.aichat")); ff; ff.Next())
		chats.Add(MakeTuple(ff.GetLastWriteTime(), ff.GetPath()));
	Sort(chats, [](const auto& a, const auto& b) {
		return a.a > b.a;
	});
	for(const auto& ch : chats) {
		String p = ch.b;
		String id = GetFileTitle(p);
		if(id != ai_chat_id) {
			String label;
			int q = ai_label_cache.Find(id);
			if(q >= 0)
				label = ai_label_cache[q];
			else {
				FileIn in(p);
				if(in) {
					in % label;
					ai_label_cache.Add(id, label);
				}
			}
			if(label.GetCount())
				ai_list.Add(id, label);
			if(ai_list.GetCount() >= 100)
				break;
		}
	}
	SetAILabel();
}

void Ide::AIList()
{
	Value id = ~ai_list;
	if(IsString(id) && LoadAIChat(id))
		return;
	AINew();
}
