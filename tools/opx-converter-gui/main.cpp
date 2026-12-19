#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>

#include <opx/opx.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr UINT kConversionFinishedMessage = WM_APP + 1;
constexpr UINT kConversionProgressMessage = WM_APP + 2;

enum ControlId : int {
    IdInputEdit = 1001,
    IdOutputEdit,
    IdBrowseInput,
    IdBrowseOutput,
    IdPresetCombo,
    IdTilingCombo,
    IdValidateCheck,
    IdReportCheck,
    IdConvertButton,
    IdCancelButton,
    IdOpenFolderButton,
    IdStatusText,
    IdProgressText,
    IdProgressBar,
    IdBackendText,
    IdFormatText,
    IdLogEdit,
    IdSummaryEdit
};

std::wstring widen_utf8(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8,
                                           0,
                                           value.data(),
                                           static_cast<int>(value.size()),
                                           nullptr,
                                           0);
    if (needed <= 0) {
        return std::wstring(value.begin(), value.end());
    }
    std::wstring result(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8,
                        0,
                        value.data(),
                        static_cast<int>(value.size()),
                        result.data(),
                        needed);
    return result;
}

std::wstring report_path_for_output(const std::filesystem::path& output) {
    std::filesystem::path report = output;
    report.replace_extension(".json");
    return report.wstring();
}

std::wstring default_output_for_input(const std::filesystem::path& input) {
    if (input.empty()) {
        return {};
    }
    std::filesystem::path output = input;
    output.replace_extension(".opx");
    return output.wstring();
}

std::wstring pointcloud_format_text(const std::filesystem::path& path) {
    if (path.empty()) {
        return L"Detected format: none";
    }
    const opx::DetectedPointCloudFormat format =
        opx::detect_pointcloud_format(path);
    return L"Detected format: " +
           widen_utf8(opx::pointcloud_format_name(format));
}

std::wstring missing_backend_message(opx::DetectedPointCloudFormat format) {
    if (format == opx::DetectedPointCloudFormat::E57 &&
        !opx::e57_support_built()) {
        return L"This OPX Converter GUI build does not include E57 support. "
               L"Use an E57-enabled package or rebuild with OPX_ENABLE_E57=ON.";
    }
    if (format == opx::DetectedPointCloudFormat::LAZ &&
        !opx::laz_support_built()) {
        return L"This OPX Converter GUI build does not include LAZ support. "
               L"Use a LASzip-enabled package or rebuild with OPX_ENABLE_LAZ=ON.";
    }
    return {};
}

std::wstring backend_status_text() {
    std::wostringstream out;
    out << L"E57: "
        << (opx::e57_support_built()
                ? widen_utf8(opx::e57_backend_name())
                : L"not included")
        << L"    LAZ: "
        << (opx::laz_support_built() ? L"LASzip" : L"not included")
        << L"    ZSTD: "
        << (opx::zstd_support_built() ? L"included" : L"not included");
    return out.str();
}

std::wstring report_summary(const opx::ConverterJobReport& report,
                            const std::filesystem::path& report_path) {
    std::wostringstream out;
    out << L"Input: " << report.input_file.wstring() << L"\r\n";
    if (report.input_file_size != 0) {
        out << L"Input size: " << report.input_file_size << L" bytes\r\n";
    }
    out << L"Output: " << report.output_file.wstring() << L"\r\n";
    out << L"Detected format: "
        << widen_utf8(opx::pointcloud_format_name(report.detected_format))
        << L"\r\n";
    if (!report.external_dependency_status.empty() &&
        report.external_dependency_status != "none") {
        out << L"Backend: "
            << widen_utf8(report.external_dependency_status) << L"\r\n";
    }
    if (!report.streaming_status.empty() &&
        report.streaming_status != "unknown") {
        out << L"Streaming: "
            << widen_utf8(report.streaming_status) << L"\r\n";
    }
    if (report.declared_point_count != 0) {
        out << L"Declared points: " << report.declared_point_count << L"\r\n";
    }
    out << L"Points: " << report.point_count << L"\r\n";
    if (!report.point_count_status.empty() &&
        report.point_count_status != "unknown") {
        out << L"Point count status: "
            << widen_utf8(report.point_count_status) << L"\r\n";
    }
    if (report.points_per_second != 0.0) {
        out << L"Throughput: "
            << static_cast<std::uint64_t>(report.points_per_second)
            << L" points/s\r\n";
    }
    if (report.input_mib_per_second != 0.0) {
        out << L"Input read/decode rate: "
            << static_cast<std::uint64_t>(report.input_mib_per_second)
            << L" MiB/s\r\n";
    }
    out << L"Scans: " << report.scan_count << L"\r\n";
    out << L"Images: " << report.image_count << L"\r\n";
    if (report.output_file_size != 0) {
        out << L"Output size: " << report.output_file_size << L" bytes\r\n";
        if (report.output_mib_per_second != 0.0) {
            out << L"Output write rate: "
                << static_cast<std::uint64_t>(report.output_mib_per_second)
                << L" MiB/s\r\n";
        }
    }
    if (report.tile_count != 0) {
        out << L"Tiles: " << report.tile_count << L"\r\n";
        if (!report.tile_strategy.empty() &&
            report.tile_strategy != "unknown") {
            out << L"Tile strategy: "
                << widen_utf8(report.tile_strategy) << L"\r\n";
        }
        if (report.max_points_per_tile != 0) {
            out << L"Max points per tile: "
                << report.max_points_per_tile << L"\r\n";
        }
        if (report.spatial_grid_cells_per_axis != 0) {
            out << L"E57 spatial grid: "
                << report.spatial_grid_cells_per_axis << L" x "
                << report.spatial_grid_cells_per_axis << L" x "
                << report.spatial_grid_cells_per_axis << L"\r\n";
        }
        if (report.spatial_grid_non_empty_cells != 0) {
            out << L"E57 non-empty grid cells: "
                << report.spatial_grid_non_empty_cells << L"\r\n";
        }
        if (report.point_tile_chunk_count != 0) {
            out << L"PointTile chunks: "
                << report.point_tile_chunk_count << L"\r\n";
        }
        out << L"Average tile payload: "
            << report.average_tile_payload_bytes << L" bytes\r\n";
        out << L"Viewer ready: "
            << (report.viewer_ready ? L"yes" : L"no") << L"\r\n";
        out << L"Viewer startup block: "
            << report.viewer_largest_startup_payload_bytes
            << L" bytes\r\n";
        out << L"Viewer overview budget: "
            << report.viewer_overview_point_budget << L" points / "
            << report.viewer_overview_tile_budget << L" tiles / "
            << report.viewer_overview_payload_budget_bytes
            << L" payload bytes\r\n";
        if (report.viewer_selected_overview_tiles != 0 ||
            report.viewer_selected_overview_source_points != 0 ||
            report.viewer_estimated_overview_points != 0) {
            out << L"Viewer initial overview: "
                << report.viewer_estimated_overview_points << L" point(s)"
                << L" from "
                << report.viewer_selected_overview_source_points
                << L" source point(s) across "
                << report.viewer_selected_overview_tiles << L" of "
                << report.tile_count << L" tile(s)\r\n";
            out << L"Viewer overview stride: "
                << report.viewer_overview_sample_stride << L"\r\n";
            out << L"Viewer overview payload: "
                << report.viewer_selected_overview_payload_bytes
                << L" bytes\r\n";
        }
        if (report.point_count != 0 &&
            (report.viewer_estimated_overview_points < report.point_count ||
             report.viewer_selected_overview_tiles < report.tile_count)) {
            out << L"Viewer note: this is an initial budgeted overview, not "
                   L"a conversion loss. Converted points: "
                << report.point_count << L"\r\n";
        }
        out << L"LodSummary: "
            << widen_utf8(report.lod_summary_status) << L" ("
            << report.lod_summary_payload_bytes << L" bytes)\r\n";
        out << L"Compression: "
            << widen_utf8(report.compression_status) << L"\r\n";
    }
    if (report.chunk_size != 0) {
        out << L"E57 chunk size: " << report.chunk_size << L"\r\n";
    }
    if (report.estimated_chunk_memory_bytes != 0) {
        out << L"Estimated chunk memory: "
            << (report.estimated_chunk_memory_bytes / (1024 * 1024))
            << L" MiB\r\n";
    }
    if (report.estimated_import_memory_bytes != 0) {
        out << L"Estimated import memory: "
            << (report.estimated_import_memory_bytes / (1024 * 1024))
            << L" MiB\r\n";
    }
    if (report.memory_guard_limit_bytes != 0) {
        out << L"Memory guard: "
            << widen_utf8(report.memory_guard_source) << L" / "
            << (report.memory_guard_limit_bytes / (1024 * 1024))
            << L" MiB\r\n";
    }
    if (report.process_peak_resident_memory_bytes != 0) {
        out << L"Peak process memory: "
            << (report.process_peak_resident_memory_bytes / (1024 * 1024))
            << L" MiB";
        if (!report.process_peak_resident_memory_source.empty() &&
            report.process_peak_resident_memory_source != "unavailable") {
            out << L" ("
                << widen_utf8(report.process_peak_resident_memory_source)
                << L")";
        }
        out << L"\r\n";
    }
    if (report.estimated_temp_storage_bytes != 0) {
        out << L"Estimated temp storage: "
            << (report.estimated_temp_storage_bytes / (1024 * 1024))
            << L" MiB\r\n";
    }
    if (report.available_temp_storage_bytes != 0) {
        out << L"Available temp storage: "
            << (report.available_temp_storage_bytes / (1024 * 1024))
            << L" MiB\r\n";
    }
    out << L"Total conversion time: " << report.conversion_seconds
        << L" s\r\n";
    out << L"Import/write time: " << report.import_seconds << L" s\r\n";
    out << L"Output analysis time: " << report.output_analysis_seconds
        << L" s\r\n";
    out << L"Validation time: " << report.validation_seconds << L" s\r\n";
    out << L"Output commit time: " << report.output_commit_seconds
        << L" s\r\n";
    out << L"CRS: " << widen_utf8(report.crs_status) << L"\r\n";
    out << L"Validation: " << widen_utf8(report.validation_result) << L"\r\n";
    out << L"Output commit: "
        << widen_utf8(report.output_commit_status) << L"\r\n";
    out << L"Cancelled: " << (report.cancelled ? L"yes" : L"no")
        << L"\r\n";
    if (!report_path.empty()) {
        out << L"Report: " << report_path.wstring() << L"\r\n";
    }
    if (!report.warnings.empty()) {
        out << L"Warnings: " << report.warnings.size() << L"\r\n";
        for (const std::string& warning : report.warnings) {
            out << L"  - " << widen_utf8(warning) << L"\r\n";
        }
    }
    if (!report.skipped_attributes.empty()) {
        out << L"Skipped attributes: "
            << report.skipped_attributes.size() << L"\r\n";
        for (const std::string& attribute : report.skipped_attributes) {
            out << L"  - " << widen_utf8(attribute) << L"\r\n";
        }
    }
    if (!report.error.empty()) {
        out << L"Error: " << widen_utf8(report.error) << L"\r\n";
    }
    return out.str();
}

std::wstring help_text() {
    return L"OPX Converter GUI Alpha\r\n\r\n"
           L"Double-click the executable to open the GUI.\r\n"
           L"Choose a point cloud file, choose an output .opx file, and click "
           L"Convert.\r\n\r\n"
           L"This build reports E57/LAZ/ZSTD backend availability in the main "
           L"window.";
}

void write_console_text(const std::wstring& text) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        return;
    }
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output != INVALID_HANDLE_VALUE && output != nullptr) {
        DWORD written = 0;
        const std::wstring line = text + L"\r\n";
        WriteConsoleW(output,
                      line.c_str(),
                      static_cast<DWORD>(line.size()),
                      &written,
                      nullptr);
    }
    FreeConsole();
}

class AppState {
public:
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
    HWND input_edit = nullptr;
    HWND output_edit = nullptr;
    HWND preset_combo = nullptr;
    HWND tiling_combo = nullptr;
    HWND validate_check = nullptr;
    HWND report_check = nullptr;
    HWND convert_button = nullptr;
    HWND cancel_button = nullptr;
    HWND open_folder_button = nullptr;
    HWND status_text = nullptr;
    HWND progress_text = nullptr;
    HWND progress_bar = nullptr;
    HWND backend_text = nullptr;
    HWND format_text = nullptr;
    HWND log_edit = nullptr;
    HWND summary_edit = nullptr;
    HFONT font = nullptr;
    std::thread worker;
    std::atomic_bool converting{false};
    std::atomic_bool cancel_requested{false};
    std::mutex result_mutex;
    opx::ConverterJobReport last_report;
    std::filesystem::path last_report_path;
    std::mutex progress_mutex;
    std::wstring progress_message = L"Progress: waiting";
    int progress_percent = 0;
};

std::wstring get_window_text(HWND hwnd) {
    const int length = GetWindowTextLengthW(hwnd);
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    if (length > 0) {
        GetWindowTextW(hwnd, text.data(), length + 1);
    }
    return text;
}

void set_text(HWND hwnd, const std::wstring& text) {
    SetWindowTextW(hwnd, text.c_str());
}

void set_font(HWND hwnd, HFONT font) {
    SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND make_control(AppState& app,
                  const wchar_t* class_name,
                  const wchar_t* text,
                  DWORD style,
                  int id) {
    HWND hwnd = CreateWindowExW(0,
                                class_name,
                                text,
                                style | WS_CHILD | WS_VISIBLE,
                                0,
                                0,
                                0,
                                0,
                                app.window,
                                reinterpret_cast<HMENU>(
                                    static_cast<INT_PTR>(id)),
                                app.instance,
                                nullptr);
    set_font(hwnd, app.font);
    return hwnd;
}

void append_log(AppState& app, const std::wstring& text) {
    const std::wstring line = text + L"\r\n";
    const LRESULT end = SendMessageW(app.log_edit, WM_GETTEXTLENGTH, 0, 0);
    SendMessageW(app.log_edit, EM_SETSEL, static_cast<WPARAM>(end),
                 static_cast<LPARAM>(end));
    SendMessageW(app.log_edit, EM_REPLACESEL, FALSE,
                 reinterpret_cast<LPARAM>(line.c_str()));
}

void update_enabled_state(AppState& app) {
    const BOOL idle = app.converting ? FALSE : TRUE;
    EnableWindow(app.input_edit, idle);
    EnableWindow(app.output_edit, idle);
    EnableWindow(GetDlgItem(app.window, IdBrowseInput), idle);
    EnableWindow(GetDlgItem(app.window, IdBrowseOutput), idle);
    EnableWindow(app.preset_combo, idle);
    EnableWindow(app.tiling_combo, idle);
    EnableWindow(app.validate_check, idle);
    EnableWindow(app.report_check, idle);
    EnableWindow(app.convert_button, idle);
    EnableWindow(app.open_folder_button, idle);
    EnableWindow(app.cancel_button, app.converting ? TRUE : FALSE);
}

void layout_controls(AppState& app, int width, int height) {
    const int margin = 14;
    const int label_w = 92;
    const int button_w = 118;
    const int row_h = 24;
    const int gap = 8;
    int y = margin;
    const int edit_x = margin + label_w;
    const int edit_w = width - edit_x - button_w - margin - gap;
    const int button_x = width - button_w - margin;

    auto place_label = [&](int id, const wchar_t* text) {
        HWND label = GetDlgItem(app.window, id);
        if (!label) {
            label = make_control(app, L"STATIC", text, WS_TABSTOP, id);
        }
        MoveWindow(label, margin, y + 4, label_w - gap, row_h, TRUE);
    };

    place_label(2001, L"Input");
    MoveWindow(app.input_edit, edit_x, y, edit_w, row_h, TRUE);
    MoveWindow(GetDlgItem(app.window, IdBrowseInput), button_x, y, button_w,
               row_h, TRUE);
    y += row_h + gap;

    place_label(2002, L"Output");
    MoveWindow(app.output_edit, edit_x, y, edit_w, row_h, TRUE);
    MoveWindow(GetDlgItem(app.window, IdBrowseOutput), button_x, y, button_w,
               row_h, TRUE);
    y += row_h + gap;

    MoveWindow(app.format_text, margin, y, width - (2 * margin), row_h, TRUE);
    y += row_h + gap;
    MoveWindow(app.backend_text, margin, y, width - (2 * margin), row_h, TRUE);
    y += row_h + gap;

    place_label(2003, L"Preset");
    MoveWindow(app.preset_combo, edit_x, y, 180, 180, TRUE);
    MoveWindow(app.validate_check, edit_x + 210, y, 180, row_h, TRUE);
    MoveWindow(app.report_check, edit_x + 390, y, 160, row_h, TRUE);
    y += row_h + gap;

    place_label(2004, L"Tiling");
    MoveWindow(app.tiling_combo, edit_x, y, 180, 180, TRUE);
    MoveWindow(app.convert_button, edit_x + 210, y, 118, row_h, TRUE);
    MoveWindow(app.cancel_button, edit_x + 336, y, 118, row_h, TRUE);
    MoveWindow(app.open_folder_button, edit_x + 462, y, 148, row_h, TRUE);
    y += row_h + gap;

    MoveWindow(app.status_text, margin, y, width - (2 * margin), row_h, TRUE);
    y += row_h + gap;
    MoveWindow(app.progress_text, margin, y, width - (2 * margin), row_h,
               TRUE);
    y += row_h + gap;
    MoveWindow(app.progress_bar, margin, y, width - (2 * margin), row_h,
               TRUE);
    y += row_h + gap;

    const int remaining = height - y - margin;
    const int log_h = remaining / 2;
    MoveWindow(app.log_edit, margin, y, width - (2 * margin), log_h, TRUE);
    y += log_h + gap;
    MoveWindow(app.summary_edit, margin, y, width - (2 * margin),
               height - y - margin, TRUE);
}

std::optional<std::wstring> choose_input_file(HWND owner) {
    wchar_t buffer[MAX_PATH] = {};
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter =
        L"Point clouds (*.e57;*.las;*.laz;*.xyz;*.txt;*.csv;*.pts;*.ptx;*.ply)"
        L"\0*.e57;*.las;*.laz;*.xyz;*.txt;*.csv;*.pts;*.ptx;*.ply\0"
        L"All files (*.*)\0*.*\0";
    dialog.lpstrFile = buffer;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&dialog)) {
        return std::wstring(buffer);
    }
    return std::nullopt;
}

std::optional<std::wstring> choose_output_file(HWND owner,
                                               const std::wstring& current) {
    wchar_t buffer[MAX_PATH] = {};
    wcsncpy_s(buffer, current.c_str(), _TRUNCATE);
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"OPX files (*.opx)\0*.opx\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = buffer;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"opx";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT;
    if (GetSaveFileNameW(&dialog)) {
        return std::wstring(buffer);
    }
    return std::nullopt;
}

opx::ConverterPreset selected_preset(const AppState& app) {
    const LRESULT index = SendMessageW(app.preset_combo, CB_GETCURSEL, 0, 0);
    if (index == 1) {
        return opx::ConverterPreset::Archive;
    }
    if (index == 2) {
        return opx::ConverterPreset::Exchange;
    }
    return opx::ConverterPreset::Viewer;
}

opx::TilingMode selected_tiling(const AppState& app) {
    const LRESULT index = SendMessageW(app.tiling_combo, CB_GETCURSEL, 0, 0);
    return index == 1 ? opx::TilingMode::FixedGrid
                      : opx::TilingMode::AdaptiveOctree;
}

void start_conversion(AppState& app) {
    if (app.converting) {
        return;
    }

    const std::filesystem::path input(get_window_text(app.input_edit));
    const std::filesystem::path output(get_window_text(app.output_edit));
    if (input.empty() || output.empty()) {
        MessageBoxW(app.window,
                    L"Choose both an input file and an output .opx file.",
                    L"OPX Converter GUI Alpha",
                    MB_ICONWARNING | MB_OK);
        return;
    }
    const opx::DetectedPointCloudFormat detected_format =
        opx::detect_pointcloud_format(input);
    set_text(app.format_text, pointcloud_format_text(input));
    if (const std::wstring backend_error =
            missing_backend_message(detected_format);
        !backend_error.empty()) {
        append_log(app, L"Conversion blocked: " + backend_error);
        set_text(app.status_text, L"Status: backend missing");
        MessageBoxW(app.window,
                    backend_error.c_str(),
                    L"OPX Converter GUI Alpha",
                    MB_ICONWARNING | MB_OK);
        return;
    }

    const bool write_report =
        SendMessageW(app.report_check, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const std::filesystem::path report_path =
        write_report ? std::filesystem::path(report_path_for_output(output))
                     : std::filesystem::path();

    opx::ConverterOptions options;
    const opx::ConverterPreset preset = selected_preset(app);
    opx::apply_converter_preset(options, preset);
    options.import_options.tiling_mode = selected_tiling(app);
    options.validate_output =
        SendMessageW(app.validate_check, BM_GETCHECK, 0, 0) == BST_CHECKED;
    options.summary = true;
    if (write_report) {
        options.incremental_report_path = report_path;
    }
    options.import_options.progress_callback =
        [&app](const opx::PointCloudImportProgress& progress) {
            std::wostringstream out;
            out << L"Progress: "
                << widen_utf8(
                       opx::pointcloud_import_progress_phase_name(
                           progress.phase))
                << L"  " << static_cast<int>(std::lround(progress.percent))
                << L"%";
            if (progress.scan_index != 0 || progress.chunk_index != 0) {
                out << L"  scan " << progress.scan_index << L" chunk "
                    << progress.chunk_index;
            }
            if (progress.imported_points != 0) {
                out << L"  imported " << progress.imported_points
                    << L" points";
            }
            if (!progress.message.empty()) {
                out << L"  " << widen_utf8(progress.message);
            }
            {
                std::lock_guard<std::mutex> lock(app.progress_mutex);
                app.progress_message = out.str();
                app.progress_percent = std::clamp(
                    static_cast<int>(std::lround(progress.percent)), 0, 100);
            }
            PostMessageW(app.window, kConversionProgressMessage, 0, 0);
        };
    options.import_options.cancellation_requested =
        [&app] { return app.cancel_requested.load(); };

    if (options.import_options.point_tile_attribute_compression ==
            opx::CompressionCodec::Zstd &&
        !opx::zstd_support_built()) {
        options.import_options.point_tile_attribute_compression =
            opx::CompressionCodec::None;
        append_log(app,
                   L"ZSTD is not included; using uncompressed PointTile "
                   L"attribute streams for this conversion.");
    }

    app.converting = true;
    app.cancel_requested = false;
    update_enabled_state(app);
    set_text(app.status_text, L"Status: importing and writing OPX...");
    append_log(app, L"Conversion started.");
    append_log(app, L"Input: " + input.wstring());
    append_log(app, L"Output: " + output.wstring());
    SendMessageW(app.progress_bar, PBM_SETPOS, 0, 0);
    set_text(app.progress_text, L"Progress: starting");

    app.worker = std::thread([&app, input, output, options, report_path]() {
        opx::ConverterJobReport report =
            opx::convert_pointcloud_file(input, output, options);
        if (!report_path.empty()) {
            try {
                opx::write_converter_report_json(report, report_path);
            } catch (const std::exception& error) {
                report.warnings.push_back(std::string("Failed to write report: ") +
                                          error.what());
            }
        }
        {
            std::lock_guard<std::mutex> lock(app.result_mutex);
            app.last_report = std::move(report);
            app.last_report_path = report_path;
        }
        PostMessageW(app.window, kConversionFinishedMessage, 0, 0);
    });
}

void finish_conversion(AppState& app) {
    if (app.worker.joinable()) {
        app.worker.join();
    }

    opx::ConverterJobReport report;
    std::filesystem::path report_path;
    {
        std::lock_guard<std::mutex> lock(app.result_mutex);
        report = app.last_report;
        report_path = app.last_report_path;
    }

    app.converting = false;
    update_enabled_state(app);
    set_text(app.status_text,
             report.success ? L"Status: done"
                            : report.cancelled ? L"Status: cancelled"
                                               : L"Status: failed");
    append_log(app,
               report.success
                   ? L"Conversion finished successfully."
                   : report.cancelled ? L"Conversion cancelled safely."
                                      : L"Conversion failed.");
    if (!report.error.empty()) {
        append_log(app, L"Error: " + widen_utf8(report.error));
    }
    if (!report_path.empty()) {
        append_log(app, L"Report: " + report_path.wstring());
    }
    set_text(app.summary_edit, report_summary(report, report_path));
}

void open_output_folder(AppState& app) {
    const std::filesystem::path output(get_window_text(app.output_edit));
    if (output.empty()) {
        return;
    }
    const std::filesystem::path folder = output.parent_path();
    if (!folder.empty()) {
        ShellExecuteW(app.window,
                      L"open",
                      folder.wstring().c_str(),
                      nullptr,
                      nullptr,
                      SW_SHOWNORMAL);
    }
}

void initialize_controls(AppState& app) {
    app.font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    app.input_edit = make_control(app,
                                  L"EDIT",
                                  L"",
                                  WS_BORDER | ES_AUTOHSCROLL,
                                  IdInputEdit);
    app.output_edit = make_control(app,
                                   L"EDIT",
                                   L"",
                                   WS_BORDER | ES_AUTOHSCROLL,
                                   IdOutputEdit);
    make_control(app, L"BUTTON", L"Browse input", WS_TABSTOP, IdBrowseInput);
    make_control(app, L"BUTTON", L"Browse output", WS_TABSTOP, IdBrowseOutput);

    app.format_text =
        make_control(app, L"STATIC", L"Detected format: none", 0, IdFormatText);
    app.backend_text =
        make_control(app, L"STATIC", backend_status_text().c_str(), 0,
                     IdBackendText);

    app.preset_combo =
        make_control(app, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                     IdPresetCombo);
    SendMessageW(app.preset_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Viewer"));
    SendMessageW(app.preset_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Archive"));
    SendMessageW(app.preset_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Exchange"));
    SendMessageW(app.preset_combo, CB_SETCURSEL, 0, 0);

    app.tiling_combo =
        make_control(app, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                     IdTilingCombo);
    SendMessageW(app.tiling_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Octree"));
    SendMessageW(app.tiling_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Fixed grid"));
    SendMessageW(app.tiling_combo, CB_SETCURSEL, 0, 0);

    app.validate_check =
        make_control(app, L"BUTTON", L"Validate after conversion",
                     BS_AUTOCHECKBOX | WS_TABSTOP, IdValidateCheck);
    SendMessageW(app.validate_check, BM_SETCHECK, BST_CHECKED, 0);
    app.report_check =
        make_control(app, L"BUTTON", L"Write report",
                     BS_AUTOCHECKBOX | WS_TABSTOP, IdReportCheck);
    SendMessageW(app.report_check, BM_SETCHECK, BST_CHECKED, 0);

    app.convert_button =
        make_control(app, L"BUTTON", L"Convert", WS_TABSTOP, IdConvertButton);
    app.cancel_button =
        make_control(app, L"BUTTON", L"Cancel", WS_TABSTOP, IdCancelButton);
    app.open_folder_button =
        make_control(app, L"BUTTON", L"Open output folder", WS_TABSTOP,
                     IdOpenFolderButton);
    app.status_text =
        make_control(app, L"STATIC", L"Status: ready", 0, IdStatusText);
    app.progress_text =
        make_control(app, L"STATIC", L"Progress: waiting", 0, IdProgressText);
    app.progress_bar = make_control(app,
                                    PROGRESS_CLASSW,
                                    L"",
                                    PBS_SMOOTH,
                                    IdProgressBar);
    SendMessageW(app.progress_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    SendMessageW(app.progress_bar, PBM_SETPOS, 0, 0);

    app.log_edit = make_control(app,
                                L"EDIT",
                                L"",
                                WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL |
                                    WS_VSCROLL | ES_READONLY,
                                IdLogEdit);
    app.summary_edit = make_control(app,
                                    L"EDIT",
                                    L"",
                                    WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL |
                                        WS_VSCROLL | ES_READONLY,
                                    IdSummaryEdit);
    update_enabled_state(app);
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam,
                             LPARAM lparam) {
    AppState* app =
        reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (message) {
    case WM_CREATE: {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        app = reinterpret_cast<AppState*>(create->lpCreateParams);
        app->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(app));
        initialize_controls(*app);
        RECT rect = {};
        GetClientRect(hwnd, &rect);
        layout_controls(*app, rect.right - rect.left, rect.bottom - rect.top);
        return 0;
    }
    case WM_SIZE:
        if (app) {
            layout_controls(*app, LOWORD(lparam), HIWORD(lparam));
        }
        return 0;
    case WM_COMMAND:
        if (!app) {
            break;
        }
        switch (LOWORD(wparam)) {
        case IdBrowseInput:
            if (auto path = choose_input_file(hwnd)) {
                set_text(app->input_edit, *path);
                if (get_window_text(app->output_edit).empty()) {
                    set_text(app->output_edit,
                             default_output_for_input(
                                 std::filesystem::path(*path)));
                }
                set_text(app->format_text,
                         pointcloud_format_text(std::filesystem::path(*path)));
            }
            return 0;
        case IdBrowseOutput:
            if (auto path = choose_output_file(
                    hwnd, get_window_text(app->output_edit))) {
                set_text(app->output_edit, *path);
            }
            return 0;
        case IdConvertButton:
            start_conversion(*app);
            return 0;
        case IdCancelButton:
            app->cancel_requested = true;
            append_log(*app,
                       L"Cancel requested. OPX will stop at the next safe "
                       L"import checkpoint and discard partial output.");
            set_text(app->status_text, L"Status: cancelling safely...");
            return 0;
        case IdOpenFolderButton:
            open_output_folder(*app);
            return 0;
        case IdInputEdit:
            if (HIWORD(wparam) == EN_CHANGE) {
                const std::filesystem::path input(
                    get_window_text(app->input_edit));
                set_text(app->format_text, pointcloud_format_text(input));
            }
            return 0;
        default:
            break;
        }
        break;
    case kConversionFinishedMessage:
        if (app) {
            finish_conversion(*app);
        }
        return 0;
    case kConversionProgressMessage:
        if (app) {
            std::wstring message;
            int percent = 0;
            {
                std::lock_guard<std::mutex> lock(app->progress_mutex);
                message = app->progress_message;
                percent = app->progress_percent;
            }
            set_text(app->progress_text, message);
            SendMessageW(app->progress_bar, PBM_SETPOS, percent, 0);
        }
        return 0;
    case WM_CLOSE:
        if (app && app->converting) {
            MessageBoxW(hwnd,
                        L"A conversion is still running. Wait for it to "
                        L"finish before closing the Alpha GUI.",
                        L"OPX Converter GUI Alpha",
                        MB_ICONINFORMATION | MB_OK);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (app && app->worker.joinable()) {
            app->worker.join();
        }
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show_command) {
    INITCOMMONCONTROLSEX common_controls = {};
    common_controls.dwSize = sizeof(common_controls);
    common_controls.dwICC = ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&common_controls);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg(argv[i]);
            if (arg == L"--help" || arg == L"-h" || arg == L"--version") {
                write_console_text(help_text());
                LocalFree(argv);
                return 0;
            }
        }
        LocalFree(argv);
    }

    AppState app;
    app.instance = instance;

    WNDCLASSW window_class = {};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = L"OPXConverterGuiAlphaWindow";
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);

    if (!RegisterClassW(&window_class)) {
        MessageBoxW(nullptr,
                    L"Failed to register OPX Converter GUI window class.",
                    L"OPX Converter GUI Alpha",
                    MB_ICONERROR | MB_OK);
        return 1;
    }

    HWND window = CreateWindowExW(0,
                                  window_class.lpszClassName,
                                  L"OPX Converter GUI Alpha",
                                  WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT,
                                  CW_USEDEFAULT,
                                  900,
                                  680,
                                  nullptr,
                                  nullptr,
                                  instance,
                                  &app);
    if (!window) {
        MessageBoxW(nullptr,
                    L"Failed to create OPX Converter GUI window.",
                    L"OPX Converter GUI Alpha",
                    MB_ICONERROR | MB_OK);
        return 1;
    }

    ShowWindow(window, show_command);
    UpdateWindow(window);

    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
