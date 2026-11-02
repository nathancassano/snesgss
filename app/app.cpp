#include "app.h"

#include <cstdio>
#include <filesystem>

#include "export.h"
#include "gsm_io.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "importers.h"
#include "modal.h"
#include "song.h"

extern const unsigned char font_cousine_regular[];
extern const size_t font_cousine_regular_size;
extern const unsigned char font_roboto_medium[];
extern const size_t font_roboto_medium_size;

namespace gss {

namespace {

std::string file_name(const std::string& path) { return std::filesystem::u8path(path).filename().u8string(); }
std::string file_dir(const std::string& path) { return std::filesystem::u8path(path).parent_path().u8string(); }

void SDLCALL audio_callback(void* userdata, SDL_AudioStream* stream, int additional, int)
{
	SpcPlayer* player = static_cast<SpcPlayer*>(userdata);
	int16_t buf[2048];
	int frames = additional / 4;
	while (frames > 0) {
		const int n = frames < 1024 ? frames : 1024;
		player->render(buf, n);
		SDL_PutAudioStreamData(stream, buf, n * 4);
		frames -= n;
	}
}

}  // namespace

App::App() : module_(new Module) { editor_.reset(new SongEditor(*module_)); }

App::~App()
{
	if (audio_) SDL_DestroyAudioStream(audio_);
}

bool App::init(SDL_Window* window, SDL_Renderer* renderer, int argc, char** argv)
{
	window_ = window;
	renderer_ = renderer;

	// configuration: next to the executable, then in the user's settings folder
	Config cfg;
	const char* base = SDL_GetBasePath();
	if (!(base && cfg.load(std::string(base) + "snesgss.cfg"))) {
		if (char* pref = SDL_GetPrefPath("snesgss", "SNES GSS")) {
			cfg.load(std::string(pref) + "snesgss.cfg");
			SDL_free(pref);
		}
	}
	config_.read(cfg);

	editor_->page_step = config_.page_step;
	editor_->auto_step = config_.auto_step;

	// audio
	player_.reset(new SpcPlayer(config_.sample_rate));
	const SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, config_.sample_rate};
	audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, player_.get());
	if (audio_) SDL_ResumeAudioStreamDevice(audio_);
	else SDL_Log("No audio output: %s", SDL_GetError());

	// interface
	ui_scale_ = SDL_GetWindowDisplayScale(window);
	if (ui_scale_ <= 0) ui_scale_ = 1.0f;

	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;  // nothing to persist yet

	ImGui::StyleColorsLight();
	ImGuiStyle& style = ImGui::GetStyle();
	style.WindowRounding = 0;
	style.FrameRounding = 2;
	style.ScaleAllSizes(ui_scale_);
	style.FontScaleDpi = ui_scale_;

	ImFontConfig fc;
	fc.FontDataOwnedByAtlas = false;
	ui_font_ = io.Fonts->AddFontFromMemoryTTF((void*)font_roboto_medium, (int)font_roboto_medium_size, 15.0f, &fc);

	// SongFontName may name a TTF file; anything else gets the bundled monospace font
	const std::string& fname = config_.font_name;
	if (fname.size() > 4 && (fname.compare(fname.size() - 4, 4, ".ttf") == 0 || fname.compare(fname.size() - 4, 4, ".TTF") == 0) &&
	    std::filesystem::exists(std::filesystem::u8path(fname)))
		pattern_font_ = io.Fonts->AddFontFromFileTTF(fname.c_str(), 16.0f);
	if (!pattern_font_)
		pattern_font_ = io.Fonts->AddFontFromMemoryTTF((void*)font_cousine_regular, (int)font_cousine_regular_size, 16.0f, &fc);
	pattern_font_size_ = config_.font_size * 96.0f / 72.0f;  // points to pixels

	ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
	ImGui_ImplSDLRenderer3_Init(renderer);

	new_module();
	if (argc > 1 && argv[1][0] != '-') open_module(argv[1]);

	update_title();
	return true;
}

// --- playback ---------------------------------------------------------------------

void App::play_song(Song& s, int start_row, bool mute, int one_sample)
{
	if (start_row >= s.length) return;

	for (int i = 0; i < CHANNELS; ++i) compiler_.channel_mute[i] = editor_->channel_mute[i];

	std::string error;
	if (!compiler_.spc_compile(*module_, s, start_row, mute, false, one_sample, &error)) {
		message(error);
		return;
	}
	player_->play(compiler_.spc_image(), SPC_FILE_SIZE);
}

void App::play_row(int row)
{
	Song t = editor_->preview_row(row);
	play_song(t, 0, true, -1);
}

void App::play_note(int note, int ins)
{
	if (ins < 0 || ins >= MAX_INSTRUMENTS) return;
	Song t = editor_->preview_note(note, ins);
	play_song(t, 0, false, ins);
}

void App::stop() { player_->stop(); }

// --- project ----------------------------------------------------------------------

void App::new_module()
{
	stop();
	*module_ = Module();
	editor_->ins_cur = 0;
	editor_->octave = 4;
	for (bool& m : editor_->channel_mute) m = false;
	editor_->change_song(0);
	editor_->clear_song(0);
	module_path_.clear();
	module_name_ = "untitled.gsm";
	compile_after_open(*module_, compiler_);
	update_title();
}

bool App::open_module(const std::string& path)
{
	Module m;
	if (!load_module(path, m)) {
		message("Can't open module");
		return false;
	}
	stop();
	*module_ = std::move(m);
	editor_->change_song(0);
	editor_->reset_view();
	module_path_ = path;
	module_name_ = file_name(path);
	compile_after_open(*module_, compiler_);
	update_title();
	return true;
}

bool App::save_module(const std::string& path)
{
	if (!gss::save_module(path, *module_)) {
		message("Can't save " + path);
		return false;
	}
	module_path_ = path;
	module_name_ = file_name(path);
	update_title();
	return true;
}

bool App::export_to(const std::string& dir)
{
	stop();

	// Export from a fresh compiler, as the command line export does, so the
	// result does not depend on what was previewed earlier in the session.
	Module copy = *module_;
	Compiler c;
	compile_after_open(copy, c);

	std::vector<OutputFile> files;
	std::string error;
	if (!export_all(copy, c, files, &error) || !write_output_files(dir, files, &error)) {
		message("Some export error: " + error);
		return false;
	}
	return true;
}

void App::update_title()
{
	const Song& s = editor_->song();
	const int d = song_duration_seconds(s);
	char title[512];
	std::snprintf(title, sizeof(title), "%s [%s] [Song %d: %s] [%dm%02ds]", VERSION_STR, module_name_.c_str(),
	              editor_->song_cur + 1, s.name.c_str(), d / 60, d % 60);
	if (title_ != title) {
		title_ = title;
		SDL_SetWindowTitle(window_, title);
	}
}

// --- file dialogs -----------------------------------------------------------------

namespace {
struct DialogRequest {
	App* app;
	int kind;
};
}  // namespace

void SDLCALL App::file_dialog_callback(void* userdata, const char* const* filelist, int)
{
	std::unique_ptr<DialogRequest> req(static_cast<DialogRequest*>(userdata));
	if (!filelist || !filelist[0]) return;  // error or cancelled

	std::vector<std::string> paths;
	for (const char* const* f = filelist; *f; ++f) paths.emplace_back(*f);

	App* app = req->app;
	const FileDialog kind = (FileDialog)req->kind;
	std::lock_guard<std::mutex> lock(app->pending_mutex_);
	app->pending_.push_back([app, kind, paths]() mutable { app->file_dialog_done(kind, std::move(paths)); });
}

void App::show_file_dialog(FileDialog kind)
{
	static const SDL_DialogFileFilter gsm[] = {{"SNES GSS project", "gsm"}, {"All files", "*"}};
	static const SDL_DialogFileFilter gsi[] = {{"SNES GSS instrument", "gsi"}, {"All files", "*"}};
	static const SDL_DialogFileFilter wav[] = {{"Wave files", "wav"}, {"All files", "*"}};
	static const SDL_DialogFileFilter spc[] = {{"SPC files", "spc"}, {"All files", "*"}};
	static const SDL_DialogFileFilter xm[] = {{"XM modules", "xm"}, {"All files", "*"}};
	static const SDL_DialogFileFilter mid[] = {{"MIDI files", "mid;midi"}, {"All files", "*"}};
	static const SDL_DialogFileFilter txt[] = {{"Text files", "txt"}, {"All files", "*"}};
	static const SDL_DialogFileFilter bnk[] = {{"SPCBank files", "bnk"}, {"All files", "*"}};

	DialogRequest* req = new DialogRequest{this, (int)kind};
	const std::string dir = module_path_.empty() ? std::string() : file_dir(module_path_);
	const char* loc = dir.empty() ? nullptr : dir.c_str();

	switch (kind) {
	case FileDialog::OPEN: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, gsm, 2, loc, false); break;
	case FileDialog::SAVE:
	case FileDialog::SAVE_AND_EXPORT:
		SDL_ShowSaveFileDialog(file_dialog_callback, req, window_, gsm, 2, module_path_.empty() ? loc : module_path_.c_str());
		break;
	case FileDialog::EXPORT_DIR: SDL_ShowOpenFolderDialog(file_dialog_callback, req, window_, loc, false); break;
	case FileDialog::EXPORT_SPC: SDL_ShowSaveFileDialog(file_dialog_callback, req, window_, spc, 2, loc); break;
	case FileDialog::IMPORT_WAV: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, wav, 2, loc, false); break;
	case FileDialog::LOAD_INSTRUMENT: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, gsi, 2, loc, true); break;
	case FileDialog::SAVE_INSTRUMENT: SDL_ShowSaveFileDialog(file_dialog_callback, req, window_, gsi, 2, loc); break;
	case FileDialog::EXTRACT_WAV: SDL_ShowSaveFileDialog(file_dialog_callback, req, window_, wav, 2, loc); break;
	case FileDialog::IMPORT_XM_SONG:
	case FileDialog::IMPORT_XM_EFFECTS: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, xm, 2, loc, false); break;
	case FileDialog::IMPORT_MIDI: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, mid, 2, loc, false); break;
	case FileDialog::IMPORT_FTM: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, txt, 2, loc, false); break;
	case FileDialog::IMPORT_BANK: SDL_ShowOpenFileDialog(file_dialog_callback, req, window_, bnk, 2, loc, false); break;
	}
}

static std::string with_extension(std::string path, const char* ext)
{
	if (std::filesystem::u8path(path).extension().empty()) path += ext;
	return path;
}

void App::file_dialog_done(FileDialog kind, std::vector<std::string> paths)
{
	const std::string& path = paths.front();
	std::string data, error;

	switch (kind) {
	case FileDialog::OPEN:
		open_module(path);
		break;

	case FileDialog::SAVE:
		save_module(with_extension(path, ".gsm"));
		break;

	case FileDialog::SAVE_AND_EXPORT: {
		const std::string p = with_extension(path, ".gsm");
		if (save_module(p)) export_to(file_dir(p));
		break;
	}

	case FileDialog::EXPORT_DIR:
		export_to(path);
		break;

	case FileDialog::EXPORT_SPC: {
		Song& s = editor_->song();
		if (!compiler_.spc_compile(*module_, s, 0, false, false, -1, &error)) {
			message(error);
			break;
		}
		if (!write_file(with_extension(path, ".spc"), export_spc(compiler_, "").data)) message("Can't write " + path);
		break;
	}

	case FileDialog::IMPORT_WAV:
		if (!read_file(path, data)) {
			message("Can't open " + path);
			break;
		}
		if (!import_wav(data, path, module_->instruments[editor_->ins_cur], &error)) {
			message(error);
			break;
		}
		samples_changed();
		break;

	case FileDialog::LOAD_INSTRUMENT:
		for (size_t i = 0; i < paths.size(); ++i) {
			const int slot = editor_->ins_cur + (int)i;
			if (slot >= MAX_INSTRUMENTS) break;
			Instrument ins;
			if (load_instrument(paths[i], ins)) module_->instruments[slot] = std::move(ins);
		}
		samples_changed();
		break;

	case FileDialog::SAVE_INSTRUMENT:
		if (!save_instrument(with_extension(path, ".gsi"), module_->instruments[editor_->ins_cur]))
			message("Can't write " + path);
		break;

	case FileDialog::EXTRACT_WAV: {
		const Instrument& ins = module_->instruments[editor_->ins_cur];
		if (!ins.has_source()) break;
		if (!write_file(with_extension(path, ".wav"), export_source_wav(ins))) message("Can't write " + path);
		break;
	}

	case FileDialog::IMPORT_XM_SONG:
	case FileDialog::IMPORT_XM_EFFECTS:
		if (!read_file(path, data)) {
			message("Can't open " + path);
			break;
		}
		if (!import_xm(data, *module_, editor_->song_cur, kind == FileDialog::IMPORT_XM_EFFECTS, &error) || !error.empty())
			message(error);
		editor_->reset_undo();
		compiler_.compile_all_songs(*module_);
		break;

	case FileDialog::IMPORT_MIDI:
		if (!read_file(path, data)) {
			message("Can't open " + path);
			break;
		}
		if (!import_midi(data, *module_, editor_->song_cur, &error)) message(error);
		editor_->reset_undo();
		compiler_.compile_all_songs(*module_);
		break;

	case FileDialog::IMPORT_FTM:
		if (!read_file(path, data)) {
			message("Can't open " + path);
			break;
		}
		open_subsong_dialog(std::move(data));
		break;

	case FileDialog::IMPORT_BANK:
		if (!read_file(path, data)) {
			message("Can't open " + path);
			break;
		}
		if (!import_spc_bank(data, *module_, &error)) message(error);
		samples_changed();
		break;
	}

	update_title();
}

void App::run_pending()
{
	std::vector<std::function<void()>> jobs;
	{
		std::lock_guard<std::mutex> lock(pending_mutex_);
		jobs.swap(pending_);
	}
	for (auto& job : jobs) job();
}

// --- frame ------------------------------------------------------------------------

void App::select_tab(Tab t)
{
	tab_request_ = t;
	tab_requested_ = true;
}

void App::event(const SDL_Event& e)
{
	ImGui_ImplSDL3_ProcessEvent(&e);

	switch (e.type) {
	case SDL_EVENT_QUIT: quit_ = true; break;
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		if (e.window.windowID == SDL_GetWindowID(window_)) quit_ = true;
		break;
	case SDL_EVENT_KEY_DOWN: key_down(e.key); break;
	case SDL_EVENT_KEY_UP: key_up(e.key); break;
	default: break;
	}
}

void App::draw_menu()
{
	if (!ImGui::BeginMainMenuBar()) return;

	if (ImGui::BeginMenu("File")) {
		if (ImGui::MenuItem("New"))
			confirm("All current data will be lost. Are you sure you want to start a new project?", [this] { new_module(); });
		ImGui::Separator();
		if (ImGui::MenuItem("Open...")) show_file_dialog(FileDialog::OPEN);
		if (ImGui::MenuItem("Save...")) show_file_dialog(FileDialog::SAVE);
		ImGui::Separator();
		if (ImGui::MenuItem("Export and Save...")) show_file_dialog(FileDialog::SAVE_AND_EXPORT);
		if (ImGui::MenuItem("Export...")) show_file_dialog(FileDialog::EXPORT_DIR);
		ImGui::Separator();
		if (ImGui::MenuItem("Exit")) quit_ = true;
		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Song")) {
		if (ImGui::MenuItem("Clear"))
			confirm("Clear current song, are you sure?", [this] {
				stop();
				editor_->clear_song(editor_->song_cur);
			});
		ImGui::Separator();
		if (ImGui::MenuItem("Clean up song text")) {
			editor_->set_undo();
			song_clean_up(editor_->song());
		}
		if (ImGui::MenuItem("Advanced transpose...")) open_transpose_dialog(false);
		if (ImGui::MenuItem("Scale volume...")) open_transpose_dialog(true);
		ImGui::Separator();
		if (ImGui::BeginMenu("Import notes from XM")) {
			if (ImGui::MenuItem("One song for all patterns...")) show_file_dialog(FileDialog::IMPORT_XM_SONG);
			if (ImGui::MenuItem("Each pattern as a separate song...")) show_file_dialog(FileDialog::IMPORT_XM_EFFECTS);
			ImGui::EndMenu();
		}
		if (ImGui::MenuItem("Import notes from MIDI...")) show_file_dialog(FileDialog::IMPORT_MIDI);
		if (ImGui::MenuItem("Import FamiTracker text...")) show_file_dialog(FileDialog::IMPORT_FTM);
		ImGui::Separator();
		if (ImGui::MenuItem("Export SPC...")) show_file_dialog(FileDialog::EXPORT_SPC);
		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Instruments")) {
		if (ImGui::MenuItem("Import SPCBank...")) show_file_dialog(FileDialog::IMPORT_BANK);
		if (ImGui::MenuItem("Cleanup instruments"))
			confirm("Remove all unused instruments from the project?", [this] { cleanup_instruments(); });
		if (ImGui::MenuItem("Extract source wave...", nullptr, false, module_->instruments[editor_->ins_cur].has_source()))
			show_file_dialog(FileDialog::EXTRACT_WAV);
		ImGui::Separator();
		if (ImGui::MenuItem("Replace instrument number...")) open_replace_dialog();
		ImGui::Separator();
		ImGui::MenuItem("Auto insert instrument number", nullptr, &editor_->auto_number);
		ImGui::Separator();
		int count = 0;
		for (int i = 0; i < MAX_INSTRUMENTS; ++i) {
			const Instrument& ins = module_->instruments[i];
			if (!ins.has_source()) continue;
			++count;
			char label[64];
			std::snprintf(label, sizeof(label), "%02d: %s##ins%d", i + 1, ins.name.c_str(), i);
			if (ImGui::MenuItem(label, nullptr, editor_->ins_cur == i)) editor_->ins_cur = i;
		}
		if (!count) ImGui::MenuItem("no instruments", nullptr, false, false);
		ImGui::EndMenu();
	}

	ImGui::TextDisabled("|");
	if (ImGui::MenuItem("Play start [F5]")) play_song(editor_->song(), 0, true, -1);
	if (ImGui::MenuItem("Play cur [F7]")) play_song(editor_->song(), editor_->row_cur, true, -1);
	if (ImGui::MenuItem("Stop [F8]")) stop();
	ImGui::TextDisabled("|");

	char label[32];
	std::snprintf(label, sizeof(label), "Octave:%d###octave", editor_->octave);
	if (ImGui::BeginMenu(label)) {
		for (int o = 1; o <= 8; ++o) {
			char n[4];
			std::snprintf(n, sizeof(n), "%d", o);
			if (ImGui::MenuItem(n, nullptr, editor_->octave == o)) editor_->octave = o;
		}
		ImGui::EndMenu();
	}
	std::snprintf(label, sizeof(label), "Autostep:%d###autostep", editor_->auto_step);
	if (ImGui::MenuItem(label)) editor_->change_auto_step(1);

	ImGui::EndMainMenuBar();
}

void App::frame()
{
	run_pending();

	ImGui_ImplSDLRenderer3_NewFrame();
	ImGui_ImplSDL3_NewFrame();
	ImGui::NewFrame();
	ImGui::PushFont(ui_font_, 0.0f);

	draw_menu();

	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(vp->WorkPos);
	ImGui::SetNextWindowSize(vp->WorkSize);
	ImGui::Begin("main", nullptr,
	             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
	                 ImGuiWindowFlags_NoBringToFrontOnFocus);

	if (ImGui::BeginTabBar("tabs")) {
		static const char* names[] = {"Song [F1]", "Song list [F2]", "Instruments [F3]", "Info [F4]"};
		for (int t = 0; t < 4; ++t) {
			ImGuiTabItemFlags flags = (tab_requested_ && tab_request_ == t) ? ImGuiTabItemFlags_SetSelected : 0;
			if (ImGui::BeginTabItem(names[t], nullptr, flags)) {
				if (tab_ != t) {
					tab_ = (Tab)t;
					// entering these tabs recompiled sizes in the original
					if (tab_ == TAB_SONG_LIST) compiler_.compile_all_songs(*module_);
					if (tab_ == TAB_INFO) {
						compiler_.compile_all_songs(*module_);
						compiler_.spc_compile(*module_, editor_->song(), 0, false, true, -1);
					}
				}
				switch (tab_) {
				case TAB_SONG: draw_song_view(); break;
				case TAB_SONG_LIST: draw_song_list(); break;
				case TAB_INSTRUMENTS: draw_instruments(); break;
				case TAB_INFO: draw_info(); break;
				}
				ImGui::EndTabItem();
			}
		}
		tab_requested_ = false;
		ImGui::EndTabBar();
	}

	ImGui::End();

	draw_dialogs();

	ImGui::PopFont();
	ImGui::Render();

	update_title();

	SDL_SetRenderScale(renderer_, ImGui::GetIO().DisplayFramebufferScale.x, ImGui::GetIO().DisplayFramebufferScale.y);
	SDL_SetRenderDrawColor(renderer_, 240, 240, 240, 255);
	SDL_RenderClear(renderer_);
	ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer_);
	SDL_RenderPresent(renderer_);
}

}  // namespace gss
