#include "VMFParser.h"
#include "Visibility.h"
#include "Writer.h"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace
{
	std::filesystem::path DefaultOutput(const std::filesystem::path& input)
	{
		return input.parent_path() / (input.stem().wstring() + L"_optimized.vmf");
	}

	struct Stats { size_t brushes = 0, faces = 0, hidden = 0; };

	int RunOptimization(const std::filesystem::path& input, const std::filesystem::path& output,
		bool debug, unsigned threads, bool overwrite, Stats& stats, std::string& error)
	{
		try {
			using clock = std::chrono::steady_clock;
			const auto t0 = clock::now();
			if (input.empty() || output.empty())
				throw std::runtime_error("Input and output paths are required.");
			if (std::filesystem::exists(output)) {
				if (std::filesystem::equivalent(input, output))
					throw std::runtime_error("Input and output refer to the same file.");
				if (!overwrite)
					throw std::runtime_error("Output already exists. Confirm replacement or use --force.");
			}

			auto brushes = VMFParser::ParseVMF(input);
			if (brushes.empty())
				throw std::runtime_error("No brushes found in the input VMF; no output was written.");
			stats.brushes = brushes.size();
			std::cout << "Parsed " << brushes.size() << " brushes.\n";
			for (const auto& b : brushes)
				stats.faces += b.faces.size();
			std::cout << "Total faces: " << stats.faces << "\n";

			const auto t1 = clock::now();
			Visibility::DetectHiddenFaces(brushes, debug, threads);
			const auto t2 = clock::now();
			for (const auto& brush : brushes)
				for (const auto& face : brush.faces)
					if (face.hidden) ++stats.hidden;

			const auto destination = std::filesystem::absolute(output);
			wchar_t temporaryName[MAX_PATH];
			if (!GetTempFileNameW(destination.parent_path().c_str(), L"vmf", 0, temporaryName))
				throw std::system_error(GetLastError(), std::system_category(), "Failed to create a temporary output file");
			struct TemporaryFile {
				std::filesystem::path path;
				~TemporaryFile() { std::error_code ignored; std::filesystem::remove(path, ignored); }
			} temporary{ temporaryName };
			Writer::ApplyNodraw(input, temporary.path, brushes);
			if (std::filesystem::exists(destination) && std::filesystem::equivalent(input, destination))
				throw std::runtime_error("Input and output refer to the same file.");
			const DWORD flags = MOVEFILE_WRITE_THROUGH | (overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
			if (!MoveFileExW(temporary.path.c_str(), destination.c_str(), flags))
				throw std::system_error(GetLastError(), std::system_category(), "Failed to save the output file");

			const auto t3 = clock::now();
			auto sec = [](clock::time_point a, clock::time_point b) {
				return std::chrono::duration<double>(b - a).count();
				};
			std::cout << "Output saved successfully.\n";
			std::cout << "Timing: parse " << sec(t0, t1) << "s, visibility " << sec(t1, t2)
				<< "s, write " << sec(t2, t3) << "s\n";
		}
		catch (const std::exception& e) {
			error = e.what();
			std::cerr << "Fatal: " << e.what() << "\n";
			return 1;
		}
		return 0;
	}

	// ---------------------------------------------------------------- GUI

	enum : int { ID_IN_EDIT = 101, ID_IN_BROWSE, ID_OUT_EDIT, ID_OUT_BROWSE, ID_RUN, ID_STATUS, ID_PROGRESS, ID_OPEN_FOLDER };
	constexpr UINT WM_APP_DONE = WM_APP + 1;

	HWND g_inEdit, g_outEdit, g_runBtn, g_status, g_progress, g_inBrowse, g_outBrowse, g_openFolder;
	HFONT g_font, g_titleFont;
	bool g_busy = false;
	std::filesystem::path g_lastOutput;

	std::wstring GetText(HWND h)
	{
		const int n = GetWindowTextLengthW(h);
		std::wstring s(static_cast<size_t>(n) + 1, L'\0');
		GetWindowTextW(h, &s[0], n + 1);
		s.resize(n);
		return s;
	}

	std::wstring ToWide(const std::string& a)
	{
		if (a.empty()) return {};
		const int n = MultiByteToWideChar(CP_ACP, 0, a.c_str(), -1, nullptr, 0);
		std::wstring s(n, L'\0');
		MultiByteToWideChar(CP_ACP, 0, a.c_str(), -1, &s[0], n);
		s.resize(n - 1);
		return s;
	}

	bool BrowseFile(HWND owner, HWND edit, bool save)
	{
		wchar_t buf[MAX_PATH * 4] = {};
		const std::wstring cur = GetText(edit);
		wcsncpy_s(buf, cur.c_str(), _TRUNCATE);

		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = owner;
		ofn.lpstrFilter = L"Valve Map File (*.vmf)\0*.vmf\0All files (*.*)\0*.*\0";
		ofn.lpstrFile = buf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(buf));
		ofn.lpstrDefExt = L"vmf";
		ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | (save ? 0 : OFN_FILEMUSTEXIST);

		const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
		if (ok)
			SetWindowTextW(edit, buf);
		return ok != FALSE;
	}

	void SetBusy(bool busy)
	{
		g_busy = busy;
		EnableWindow(g_openFolder, !busy && !g_lastOutput.empty());
		EnableWindow(g_runBtn, !busy);
		EnableWindow(g_inEdit, !busy);
		EnableWindow(g_outEdit, !busy);
		EnableWindow(g_inBrowse, !busy);
		EnableWindow(g_outBrowse, !busy);
		ShowWindow(g_progress, busy ? SW_SHOW : SW_HIDE);
		SendMessageW(g_progress, PBM_SETMARQUEE, busy ? TRUE : FALSE, 30);
	}

	struct Result { int code = 1; double seconds = 0; std::string error; std::filesystem::path output; Stats stats; };

	HWND MakeChild(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, DWORD exStyle = 0)
	{
		HWND c = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
			parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
		SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
		return c;
	}

	LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		switch (msg)
		{
		case WM_CREATE:
		{
			NONCLIENTMETRICSW ncm{ sizeof(ncm) };
			SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
			g_font = CreateFontIndirectW(&ncm.lfMessageFont);

			LOGFONTW title = ncm.lfMessageFont;
			title.lfHeight = -24;
			title.lfWeight = FW_SEMIBOLD;
			g_titleFont = CreateFontIndirectW(&title);
			HWND heading = MakeChild(hwnd, L"STATIC", L"VMF Optimizer", 0, 24, 20, 600, 32, 0);
			SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(g_titleFont), TRUE);
			MakeChild(hwnd, L"STATIC", L"Reduce hidden brush faces while keeping your original map safe.", 0, 25, 58, 600, 22, 0);
			MakeChild(hwnd, L"STATIC", L"SOURCE MAP", 0, 25, 100, 400, 20, 0);
			g_inEdit = MakeChild(hwnd, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 25, 124, 480, 26, ID_IN_EDIT, WS_EX_CLIENTEDGE);
			g_inBrowse = MakeChild(hwnd, L"BUTTON", L"Browse...", WS_TABSTOP, 515, 122, 110, 30, ID_IN_BROWSE);
			MakeChild(hwnd, L"STATIC", L"OUTPUT FILE", 0, 25, 174, 400, 20, 0);
			g_outEdit = MakeChild(hwnd, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 25, 198, 480, 26, ID_OUT_EDIT, WS_EX_CLIENTEDGE);
			g_outBrowse = MakeChild(hwnd, L"BUTTON", L"Browse...", WS_TABSTOP, 515, 196, 110, 30, ID_OUT_BROWSE);
			MakeChild(hwnd, L"STATIC", L"Use a backup and inspect the result in Hammer before compiling.", 0, 25, 243, 600, 22, 0);
			g_runBtn = MakeChild(hwnd, L"BUTTON", L"Optimize map", WS_TABSTOP | BS_DEFPUSHBUTTON, 25, 279, 150, 36, ID_RUN);
			g_openFolder = MakeChild(hwnd, L"BUTTON", L"Open output folder", WS_TABSTOP, 185, 279, 150, 36, ID_OPEN_FOLDER);
			EnableWindow(g_openFolder, FALSE);
			g_progress = MakeChild(hwnd, PROGRESS_CLASSW, L"", PBS_MARQUEE, 355, 287, 270, 20, ID_PROGRESS);
			ShowWindow(g_progress, SW_HIDE);
			g_status = MakeChild(hwnd, L"STATIC", L"Ready. Choose a source VMF to get started.", SS_LEFT, 25, 338, 600, 56, ID_STATUS);
			return 0;
		}
		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
			case ID_IN_BROWSE:
			{
				const auto previous = GetText(g_inEdit);
				const auto output = GetText(g_outEdit);
				if (BrowseFile(hwnd, g_inEdit, false) &&
					(output.empty() || (!previous.empty() && output == DefaultOutput(previous).wstring())))
					SetWindowTextW(g_outEdit, DefaultOutput(GetText(g_inEdit)).c_str());
				return 0;
			}
			case ID_OUT_BROWSE:
				BrowseFile(hwnd, g_outEdit, true);
				return 0;
			case ID_OPEN_FOLDER:
				if (!g_lastOutput.empty() && reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", g_lastOutput.parent_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
					MessageBoxW(hwnd, L"Could not open the output folder.", L"VMF Optimizer", MB_ICONERROR);
				return 0;
			case ID_RUN:
			{
				const std::filesystem::path in = GetText(g_inEdit);
				std::filesystem::path out = GetText(g_outEdit);
				std::error_code ec;
				if (in.empty() || !std::filesystem::is_regular_file(in, ec)) {
					MessageBoxW(hwnd, L"Choose an existing source VMF file.", L"VMF Optimizer", MB_ICONWARNING);
					return 0;
				}
				if (out.empty()) {
					out = DefaultOutput(in);
					SetWindowTextW(g_outEdit, out.c_str());
				}
				out = std::filesystem::absolute(out, ec);
				if (ec) {
					MessageBoxW(hwnd, L"The output path is invalid.", L"VMF Optimizer", MB_ICONWARNING);
					return 0;
				}
				bool overwrite = false;
				if (std::filesystem::exists(out, ec)) {
					if (std::filesystem::equivalent(in, out, ec)) {
						MessageBoxW(hwnd, L"The output must not be the source file.", L"VMF Optimizer", MB_ICONWARNING);
						return 0;
					}
					if (MessageBoxW(hwnd, L"The output file already exists. Replace it?", L"VMF Optimizer", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
						return 0;
					overwrite = true;
				}

				g_lastOutput.clear();
				SetBusy(true);
				SetWindowTextW(g_status, L"Optimizing... Please keep this window open.");
				try {
					std::thread([hwnd, in, out, overwrite]() {
						const auto t0 = std::chrono::steady_clock::now();
						auto result = std::make_unique<Result>();
						result->output = out;
						result->code = RunOptimization(in, out, false, 0, overwrite, result->stats, result->error);
						result->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
						if (PostMessageW(hwnd, WM_APP_DONE, 0, reinterpret_cast<LPARAM>(result.get())))
							result.release();
					}).detach();
				}
				catch (const std::system_error& error) {
					SetBusy(false);
					SetWindowTextW(g_status, L"Could not start optimization.");
					MessageBoxW(hwnd, ToWide(error.what()).c_str(), L"VMF Optimizer", MB_ICONERROR);
				}
				return 0;
			}
			}
			break;
		case WM_APP_DONE:
		{
			std::unique_ptr<Result> r(reinterpret_cast<Result*>(lParam));
			wchar_t msgBuf[1024];
			if (r->code == 0) {
				g_lastOutput = r->output;
				swprintf_s(msgBuf, L"Finished in %.2f s.  %zu brushes, %zu faces parsed.\r\n%zu faces identified as hidden. Review the result in Hammer.",
					r->seconds, r->stats.brushes, r->stats.faces, r->stats.hidden);
				SetWindowTextW(g_status, msgBuf);
			}
			else {
				const std::wstring error = ToWide(r->error);
				SetWindowTextW(g_status, L"Optimization failed. No output was replaced.");
				MessageBoxW(hwnd, error.c_str(), L"VMF Optimizer", MB_ICONERROR);
			}
			SetBusy(false);
			return 0;
		}
		case WM_CLOSE:
			if (g_busy) {
				MessageBoxW(hwnd, L"Please wait until optimization is complete.", L"VMF Optimizer", MB_ICONINFORMATION);
				return 0;
			}
			break;
		case WM_CTLCOLORSTATIC:
			SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
			return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
		case WM_DESTROY:
			DeleteObject(g_titleFont);
			DeleteObject(g_font);
			PostQuitMessage(0);
			return 0;
		}
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}

	int RunGui()
	{
		// Launched from Explorer: hide the console created for us.
		DWORD pids[2];
		if (GetConsoleProcessList(pids, 2) <= 1)
			FreeConsole();

		INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
		InitCommonControlsEx(&icc);

		HINSTANCE hInst = GetModuleHandleW(nullptr);
		WNDCLASSEXW wc{ sizeof(wc) };
		wc.lpfnWndProc = WndProc;
		wc.hInstance = hInst;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
		wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
		wc.lpszClassName = L"VMFOptimizerWindow";
		RegisterClassExW(&wc);

		RECT rc{ 0, 0, 650, 410 };
		const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		AdjustWindowRect(&rc, style, FALSE);
		HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"VMF Optimizer", style,
			CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
			nullptr, nullptr, hInst, nullptr);
		ShowWindow(hwnd, SW_SHOWNORMAL);
		UpdateWindow(hwnd);

		MSG m;
		while (GetMessageW(&m, nullptr, 0, 0) > 0) {
			if (!IsDialogMessageW(hwnd, &m)) {
				TranslateMessage(&m);
				DispatchMessageW(&m);
			}
		}
		return 0;
	}
}

int wmain(int argc, wchar_t** argv) {
	if (argc < 2)
		return RunGui();

	std::vector<std::filesystem::path> positional;
	bool debug = false, overwrite = false;
	unsigned threads = 0;
	for (int i = 1; i < argc; ++i) {
		const std::wstring arg = argv[i];
		if (arg == L"-debug") debug = true;
		else if (arg == L"--force") overwrite = true;
		else if (arg == L"-threads") {
			if (++i >= argc) { std::cerr << "Error: -threads requires a positive integer.\n"; return 1; }
			try {
				const std::wstring value = argv[i];
				if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos)
					throw std::invalid_argument("threads");
				size_t consumed = 0;
				const unsigned long n = std::stoul(value, &consumed);
				if (consumed != value.size() || n == 0 || n > 256)
					throw std::out_of_range("threads");
				threads = static_cast<unsigned>(n);
			} catch (const std::exception&) {
				std::cerr << "Error: -threads requires a positive integer.\n"; return 1;
			}
		}
		else if (arg == L"-h" || arg == L"--help" || arg == L"/?") {
			std::cout << "Usage: VMFOptimizer.exe \"map.vmf\" [\"output.vmf\"] [-debug] [-threads N] [--force]\n"
				<< "Without arguments: opens the graphical interface. --force replaces an existing output.\n";
			return 0;
		}
		else if (!arg.empty() && arg[0] == L'-') {
			std::cerr << "Error: unknown option. Use --help for usage.\n"; return 1;
		}
		else positional.emplace_back(arg);
	}
	if (positional.empty() || positional.size() > 2) {
		std::cerr << "Error: specify an input VMF and optionally an output VMF. Use --help for usage.\n";
		return 1;
	}
	const auto& input = positional[0];
	const auto output = positional.size() > 1 ? positional[1] : DefaultOutput(input);
	Stats stats;
	std::string error;
	return RunOptimization(input, output, debug, threads, overwrite, stats, error);
}
