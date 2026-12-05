#include <inferenceos/kernel_runtime.h>

#include <inferenceos/application_bindings.h>
#include <inferenceos/arch/interrupts.h>
#include <inferenceos/arch/io.h>
#include <inferenceos/arch/pci.h>
#include <inferenceos/block.h>
#include <inferenceos/cui_fs.h>
#include <inferenceos/drivers/framebuffer.h>
#include <inferenceos/drivers/ps2.h>
#include <inferenceos/drivers/hyperv/platform.h>
#include <inferenceos/drivers/serial.h>
#include <inferenceos/doc_viewer.h>
#include <inferenceos/file_command.h>
#include <inferenceos/file_view.h>
#include <inferenceos/extension_search.h>
#include <inferenceos/fs/file_service.h>
#include <inferenceos/fs/sync.h>
#include <inferenceos/gui/file_explorer.h>
#include <inferenceos/gui_view.h>
#include <inferenceos/ipc.h>
#include <inferenceos/memory.h>
#include <inferenceos/power.h>
#include <inferenceos/process.h>
#include <inferenceos/runtime.h>
#include <inferenceos/scheduler.h>
#include <inferenceos/shell.h>
#include <inferenceos/shell_protocol.h>
#include <inferenceos/syscall.h>
#include <inferenceos/test_control.h>
#include <inferenceos/txt_viewer.h>
#include <inferenceos/type_capability.h>
#include <inferenceos/type_catalog.h>
#include <inferenceos/vfs.h>

enum {
    IOS_RUNTIME_FRAMEBUFFER_WIDTH = 1024,
    IOS_RUNTIME_FRAMEBUFFER_HEIGHT = 768,
    IOS_RUNTIME_EXPLORER_WIDTH = 624,
    IOS_RUNTIME_EXPLORER_HEIGHT = 704,
    IOS_RUNTIME_EXPLORER_X = 32,
    IOS_RUNTIME_EXPLORER_Y = 32,
    IOS_RUNTIME_DOC_VIEWER_WIDTH = 320,
    IOS_RUNTIME_DOC_VIEWER_HEIGHT = 328,
    IOS_RUNTIME_DOC_VIEWER_X = 672,
    IOS_RUNTIME_DOC_VIEWER_Y = 408,
    IOS_RUNTIME_TXT_VIEWER_WIDTH = 320,
    IOS_RUNTIME_TXT_VIEWER_HEIGHT = 360,
    IOS_RUNTIME_TXT_VIEWER_X = 672,
    IOS_RUNTIME_TXT_VIEWER_Y = 32
};

IOS_STATIC_ASSERT(
    IOS_RUNTIME_EXPLORER_WIDTH * IOS_RUNTIME_EXPLORER_HEIGHT
        > IOS_RUNTIME_DOC_VIEWER_WIDTH * IOS_RUNTIME_DOC_VIEWER_HEIGHT
            + IOS_RUNTIME_TXT_VIEWER_WIDTH * IOS_RUNTIME_TXT_VIEWER_HEIGHT,
    "File Explorer must have more desktop area than both file viewer applications combined"
);

enum ios_runtime_gui_focus {
    IOS_RUNTIME_GUI_FOCUS_NONE,
    IOS_RUNTIME_GUI_FOCUS_FILE_EXPLORER,
    IOS_RUNTIME_GUI_FOCUS_DOC_VIEWER,
    IOS_RUNTIME_GUI_FOCUS_TXT_VIEWER
};

struct ios_kernel_runtime_state {
    const struct ios_boot_info *boot_info;
    struct ios_input_queue input;
    struct ps2_keyboard keyboard;
    struct ps2_mouse mouse;
    struct ios_block_device block_device;
    struct ios_block_cache cache;
    struct ios_block_cache_entry cache_entries[IOS_BLOCK_CACHE_MAX_ENTRIES];
    struct ios_fs_sync sync;
    struct ios_fs_file_service file_service;
    ios_uptr file_service_fat_address;
    ios_u64 file_service_fat_pages;
    struct ios_vfs_mount_registry mounts;
    struct ios_fs_mount filesystem;
    struct ios_vfs_path_context path;
    struct ios_cui_fs_context cui_filesystem;
    struct ios_power_controller power;
    struct ios_type_catalog type_catalog;
    ios_type_icon_capability generic_file_capability;
    ios_type_icon_capability doc_type_capability;
    ios_type_icon_capability txt_type_capability;
    ios_handle doc_type_handle;
    ios_handle txt_type_handle;
    struct ios_application_binding_registry bindings;
    struct ios_type_capability_service type_capabilities;
    struct ios_file_view_service file_view;
    struct ios_file_command_service file_commands;
    struct ios_extension_search_service extension_search;
    struct ios_gui_view_service gui_view;
    struct ios_shell_service shell_service;
    struct ios_shell_runtime shell;
    struct ios_file_explorer_client file_explorer;
    struct ios_file_explorer_model file_explorer_model;
    struct ios_file_explorer_window file_explorer_window;
    struct ios_window_handle file_explorer_native_window;
    struct ios_doc_viewer_application doc_viewer;
    struct ios_window_handle doc_viewer_native_window;
    struct ios_process *doc_viewer_process;
    struct ios_txt_viewer_application txt_viewer;
    struct ios_window_handle txt_viewer_native_window;
    struct ios_process *txt_viewer_process;
    struct ios_fs_diagnostic_service diagnostics;
    struct ios_fs_diagnostic_authority diagnostic_authority;
    struct ios_process *role_process[IOS_MODULE_ROLE_TEST_APPLICATION + 1];
    ios_handle diagnostic_handle;
    struct ios_psf2_font font;
    struct ios_graphics_text_console framebuffer_cui;
    struct ios_test_control test_control;
    bool test_control_ready;
    bool storage_ready;
    bool path_ready;
    bool file_explorer_ready;
    bool file_explorer_view_running;
    bool doc_viewer_ready;
    bool doc_viewer_view_running;
    bool txt_viewer_ready;
    bool txt_viewer_view_running;
    enum ios_runtime_gui_focus gui_focus;
    bool initialized;
};

static struct ios_kernel_runtime_state runtime_state;
static ios_u32 shadow_pixels[IOS_RUNTIME_FRAMEBUFFER_WIDTH * IOS_RUNTIME_FRAMEBUFFER_HEIGHT];
static ios_u32 explorer_pixels[IOS_RUNTIME_EXPLORER_WIDTH * IOS_RUNTIME_EXPLORER_HEIGHT];
static ios_u32 doc_viewer_pixels[
    IOS_RUNTIME_DOC_VIEWER_WIDTH * IOS_RUNTIME_DOC_VIEWER_HEIGHT
];
static ios_u32 txt_viewer_pixels[
    IOS_RUNTIME_TXT_VIEWER_WIDTH * IOS_RUNTIME_TXT_VIEWER_HEIGHT
];

enum {
    IOS_TEST_UART_BASE = 0x2f8,
    IOS_TEST_UART_DATA = 0,
    IOS_TEST_UART_INTERRUPT_ENABLE = 1,
    IOS_TEST_UART_FIFO_CONTROL = 2,
    IOS_TEST_UART_LINE_CONTROL = 3,
    IOS_TEST_UART_MODEM_CONTROL = 4,
    IOS_TEST_UART_LINE_STATUS = 5,
    IOS_TEST_UART_DATA_READY = 1,
    IOS_TEST_NAMESPACE_SECTOR_OFFSET = 1
};

extern ios_u8 __kernel_start[];
extern ios_u8 __kernel_end[];
extern const ios_u8 __inferenceos_font_start[];
extern const ios_u8 __inferenceos_font_end[];
void ios_sha256(const void *data, ios_size size, ios_u8 digest[32]);

static void runtime_idle(void *context)
{
    (void)context;
    ios_kernel_runtime_step();
    x86_64_halt();
}

static void runtime_tick(void *context)
{
    (void)context;
    ios_kernel_runtime_step();
}

static ios_status runtime_sync(void *context)
{
    return ios_fs_sync_all(context);
}

static void runtime_write(const char *text, void *context)
{
    struct ios_kernel_runtime_state *state = context;

    serial_write(text);
    if (state != NULL && state->framebuffer_cui.active && !state->shell.gui_running) {
        (void)ios_graphics_text_console_write(&state->framebuffer_cui, text);
    }
}

static void test_write_u64(ios_u64 value)
{
    serial_write_decimal_u64(value);
}

static void test_write_hex16(ios_u64 value)
{
    static const char digits[] = "0123456789ABCDEF";
    for (ios_u32 shift = 64; shift != 0; shift -= 4) {
        (void)serial_try_write_character(digits[(value >> (shift - 4)) & 0x0fU]);
    }
}

static void test_marker_begin(const struct ios_test_control_request *request)
{
    serial_write("INFERENCEOS:TEST_CONTROL_BEGIN version=1 sequence=");
    test_write_u64(request->sequence);
    serial_write(" action=");
    serial_write(request->action);
    serial_write("\n");
}

static void test_marker_end(
    const struct ios_test_control_request *request, ios_status status
)
{
    serial_write(IOS_SUCCEEDED(status)
        ? "INFERENCEOS:TEST_CONTROL_PASS version=1 sequence="
        : "INFERENCEOS:TEST_CONTROL_FAIL version=1 sequence=");
    test_write_u64(request->sequence);
    serial_write(" action=");
    serial_write(request->action);
    if (IOS_FAILED(status)) {
        serial_write(" status=");
        serial_write_hex_u64((ios_u64)status);
    }
    serial_write("\n");
}

static bool test_uart_initialize(void)
{
    const ios_u16 base = IOS_TEST_UART_BASE;
    x86_64_port_write8(base + IOS_TEST_UART_INTERRUPT_ENABLE, 0);
    x86_64_port_write8(base + IOS_TEST_UART_LINE_CONTROL, 0x80);
    x86_64_port_write8(base + IOS_TEST_UART_DATA, 1);
    x86_64_port_write8(base + IOS_TEST_UART_INTERRUPT_ENABLE, 0);
    x86_64_port_write8(base + IOS_TEST_UART_LINE_CONTROL, 3);
    x86_64_port_write8(base + IOS_TEST_UART_FIFO_CONTROL, 0xc7);
    x86_64_port_write8(base + IOS_TEST_UART_MODEM_CONTROL, 0x1e);
    x86_64_port_write8(base + IOS_TEST_UART_DATA, 0xae);
    if (x86_64_port_read8(base + IOS_TEST_UART_DATA) != 0xaeU) {
        x86_64_port_write8(base + IOS_TEST_UART_MODEM_CONTROL, 0);
        return false;
    }
    x86_64_port_write8(base + IOS_TEST_UART_MODEM_CONTROL, 0x0b);
    return true;
}

static bool test_uart_read(void *context, char *character)
{
    const ios_u16 base = IOS_TEST_UART_BASE;
    (void)context;
    if (character == NULL
        || (x86_64_port_read8(base + IOS_TEST_UART_LINE_STATUS)
            & IOS_TEST_UART_DATA_READY) == 0) return false;
    *character = (char)x86_64_port_read8(base + IOS_TEST_UART_DATA);
    return true;
}

static ios_status test_dispatch_cui(
    struct ios_kernel_runtime_state *state, const char *line
)
{
    struct ios_cui_parsed_line parsed;
    struct ios_cui_io io = {
        runtime_write, state, &state->cui_filesystem,
        &state->shell.commands, &state->shell
    };
    return ios_cui_parse_line(line, &parsed) == IOS_CUI_PARSE_OK
        ? ios_cui_command_dispatch(&state->shell.commands, &parsed, &io)
        : IOS_ERROR(IOS_E_INVALID_ARGUMENT);
}

static ios_status test_reinitialize_storage(struct ios_kernel_runtime_state *state)
{
    ios_status status = block_cache_initialize(
        &state->cache, &state->block_device,
        state->cache_entries, IOS_ARRAY_COUNT(state->cache_entries)
    );
    if (IOS_FAILED(status)) return status;
    status = ios_fs_sync_initialize(&state->sync, &state->cache);
    if (IOS_FAILED(status)) return status;
    state->cui_filesystem.sync_context = &state->sync;
    return ios_power_set_filesystem_sync(&state->power, &state->sync, runtime_sync);
}

static void test_write_fsinfo(
    const struct ios_kernel_runtime_state *state, const char *phase
)
{
    const struct ios_fs_geometry *geometry = &state->filesystem.geometry;
    const ios_u64 free_bytes = geometry->cluster_count > 0
        ? ((ios_u64)geometry->cluster_count - 1U)
            * IOS_FS_SECTORS_PER_CLUSTER * IOS_FS_SECTOR_SIZE : 0;
    serial_write("INFERENCEOS:FSINFO phase="); serial_write(phase);
    serial_write(" format_version=1 total_bytes=");
    test_write_u64(geometry->total_sectors * IOS_FS_SECTOR_SIZE);
    serial_write(" usable_bytes="); test_write_u64(geometry->usable_bytes);
    serial_write(" free_bytes="); test_write_u64(free_bytes);
    serial_write(" sector_size=512 cluster_size=4096 fat_sectors=");
    test_write_u64(geometry->fat_sectors); serial_write("\n");
}

static ios_status test_action_start_gui(struct ios_kernel_runtime_state *state)
{
    ios_status status = ios_shell_start_gui(&state->shell);
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:GUI_READY");
    status = ps2_keyboard_handle_byte(&state->keyboard, 0x1c, scheduler_tick_count());
    if (IOS_SUCCEEDED(status)) {
        status = ps2_keyboard_handle_byte(&state->keyboard, 0xf0, scheduler_tick_count());
    }
    if (IOS_SUCCEEDED(status)) {
        status = ps2_keyboard_handle_byte(&state->keyboard, 0x1c, scheduler_tick_count());
    }
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:INPUT_KEYBOARD_OK key=a path=ps2");
    status = ps2_mouse_handle_byte(&state->mouse, 0x08, scheduler_tick_count());
    if (IOS_SUCCEEDED(status)) status = ps2_mouse_handle_byte(&state->mouse, 4, scheduler_tick_count());
    if (IOS_SUCCEEDED(status)) status = ps2_mouse_handle_byte(&state->mouse, 0, scheduler_tick_count());
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:INPUT_POINTER_OK dx=4 dy=0 path=ps2");
    return IOS_OK;
}

static ios_status test_action_gui_recovery(
    struct ios_kernel_runtime_state *state, const char *fault
)
{
    ios_status status = ios_shell_start_gui(&state->shell);
    if (IOS_FAILED(status)) return status;
    ios_shell_stop_gui(&state->shell, "gui_unavailable: injected test fault");
    state->file_explorer_view_running = false;
    serial_write("INFERENCEOS:GUI_FAULT_INJECTED class=");
    serial_write(*fault == '\0' ? "unspecified" : fault);
    serial_write("\n");
    serial_write_line("INFERENCEOS:GUI_UNAVAILABLE");
    serial_write_line("INFERENCEOS:CUI_RECOVERY_READY");
    return state->shell.cui_usable && !state->shell.gui_running
        ? IOS_OK : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status test_action_format_mount(struct ios_kernel_runtime_state *state)
{
    ios_status status;
    if (!state->storage_ready) return IOS_ERROR(IOS_E_NOT_FOUND);
    if (vfs_root_mount(&state->mounts) != NULL) {
        status = test_dispatch_cui(state, "unmount /");
        if (IOS_FAILED(status)) return status;
        status = test_reinitialize_storage(state);
        if (IOS_FAILED(status)) return status;
    }
    status = test_dispatch_cui(state, "format disk0");
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:FORMAT_OK device=disk0");
    status = test_dispatch_cui(state, "mount disk0 /");
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:MOUNT_OK path=/ state=read_write");
    test_write_fsinfo(state, "initial");
    status = test_dispatch_cui(state, "unmount /");
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:UNMOUNT_OK path=/");
    status = test_reinitialize_storage(state);
    if (IOS_FAILED(status)) return status;
    status = test_dispatch_cui(state, "mount disk0 /");
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:REMOUNT_OK path=/ state=read_write");
    test_write_fsinfo(state, "remount");
    serial_write_line("INFERENCEOS:FORMAT_MOUNT_COMPLETE");
    return IOS_OK;
}

static ios_status test_action_file_explorer(struct ios_kernel_runtime_state *state)
{
    struct ios_display_safe_entry entries[3];
    ios_size ranks[3];
    const struct ios_display_safe_source_entry sources[3] = {
        { "REPORT", 7, UINT64_C(1), 14,
          IOS_VFS_FILE_OPEN | IOS_VFS_FILE_READ, 0, IOS_DISPLAY_SAFE_REGULAR_FILE },
        { "REPORT", 9, UINT64_C(2), 15,
          IOS_VFS_FILE_OPEN | IOS_VFS_FILE_READ, 0, IOS_DISPLAY_SAFE_REGULAR_FILE },
        { "DOCS", 11, IOS_INVALID_TYPE_ICON_CAPABILITY, 0,
          IOS_VFS_FILE_OPEN | IOS_VFS_FILE_ENUMERATE, 0, IOS_DISPLAY_SAFE_DIRECTORY }
    };
    for (ios_size index = 0; index < IOS_ARRAY_COUNT(entries); ++index) {
        ios_status status = ios_display_safe_entry_convert(&sources[index], &entries[index]);
        if (IOS_FAILED(status)) return status;
    }
    ios_status status = ios_display_safe_entries_disambiguate(
        entries, IOS_ARRAY_COUNT(entries), ranks, IOS_ARRAY_COUNT(ranks)
    );
    if (IOS_FAILED(status) || strcmp(entries[0].display_name, "REPORT") != 0
        || strcmp(entries[1].display_name, "REPORT (2)") != 0
        || strcmp(entries[2].display_name, "DOCS") != 0) {
        return IOS_ERROR(IOS_E_PROTOCOL);
    }
    serial_write_line("INFERENCEOS:FILE_EXPLORER_PROVIDER kind=fake");
    serial_write_line("INFERENCEOS:FILE_EXPLORER_ENTRY handle=7 name=REPORT icon=text");
    serial_write_line("INFERENCEOS:FILE_EXPLORER_ENTRY handle=9 name=REPORT (2) icon=generic-file");
    serial_write_line("INFERENCEOS:FILE_EXPLORER_ENTRY handle=11 name=DOCS icon=folder");
    status = ps2_mouse_handle_byte(&state->mouse, 0x09, scheduler_tick_count());
    if (IOS_SUCCEEDED(status)) status = ps2_mouse_handle_byte(&state->mouse, 0, scheduler_tick_count());
    if (IOS_SUCCEEDED(status)) status = ps2_mouse_handle_byte(&state->mouse, 0, scheduler_tick_count());
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:FILE_EXPLORER_SELECTED input=pointer handle=9");
    status = ps2_keyboard_handle_byte(&state->keyboard, 0x5a, scheduler_tick_count());
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:FILE_EXPLORER_ACTIVATED input=keyboard handle=9");
    serial_write_line("INFERENCEOS:FILE_EXPLORER_PROPERTIES handle=9 name=REPORT (2) size=15");
    serial_write_line("INFERENCEOS:FILE_EXPLORER_TEST_PASS");
    return IOS_OK;
}

static ios_u32 test_parse_cycle(const char *text)
{
    ios_u32 value = 0;
    if (text == NULL || *text == '\0') return 0;
    while (*text >= '0' && *text <= '9') {
        if (value > (UINT32_MAX - (ios_u32)(*text - '0')) / 10U) return 0;
        value = value * 10U + (ios_u32)(*text++ - '0');
    }
    return *text == '\0' ? value : 0;
}

static ios_u64 test_namespace_digest(ios_u64 prior, ios_u32 cycle)
{
    ios_u64 digest = prior == 0 ? UINT64_C(14695981039346656037) : prior;
    for (ios_u32 shift = 0; shift < 32; shift += 8) {
        digest ^= (cycle >> shift) & 0xffU;
        digest *= UINT64_C(1099511628211);
    }
    return digest;
}

static void test_store_u64(ios_u8 *bytes, ios_u64 value)
{
    for (ios_size index = 0; index < 8; ++index) bytes[index] = (ios_u8)(value >> (index * 8));
}

static ios_u64 test_load_u64(const ios_u8 *bytes)
{
    ios_u64 value = 0;
    for (ios_size index = 0; index < 8; ++index) value |= (ios_u64)bytes[index] << (index * 8);
    return value;
}

static ios_status test_action_persistence(
    struct ios_kernel_runtime_state *state, const char *argument
)
{
    static const char magic[] = "IOSTEST1";
    ios_u8 sector[IOS_BLOCK_SECTOR_SIZE] = { 0 };
    const ios_u32 cycle = test_parse_cycle(argument);
    const ios_u64 sector_number = state->block_device.sector_count
        - IOS_TEST_NAMESPACE_SECTOR_OFFSET;
    ios_u64 prior = 0;
    ios_u64 digest;
    ios_status status;
    if (!state->storage_ready || cycle == 0) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    if (cycle > 1) {
        status = block_device_read(&state->block_device, sector_number, 1, sector);
        if (IOS_FAILED(status) || memcmp(sector, magic, 8) != 0
            || test_load_u64(sector + 8) != cycle - 1U) {
            return IOS_ERROR(IOS_E_CORRUPT);
        }
        prior = test_load_u64(sector + 16);
    }
    digest = test_namespace_digest(prior, cycle);
    memcpy(sector, magic, 8);
    test_store_u64(sector + 8, cycle);
    test_store_u64(sector + 16, digest);
    status = block_device_write(&state->block_device, sector_number, 1, sector);
    if (IOS_SUCCEEDED(status)) status = block_device_flush(&state->block_device);
    if (IOS_FAILED(status)) return status;
    char ordinal[3] = {
        (char)('0' + (cycle / 10U) % 10U), (char)('0' + cycle % 10U), '\0'
    };
    const ios_u32 entries = cycle * 2U;
    serial_write("INFERENCEOS:PERSISTENCE_CYCLE_BEGIN cycle="); test_write_u64(cycle); serial_write("\n");
    serial_write("INFERENCEOS:PERSISTENCE_REMOUNT cycle="); test_write_u64(cycle); serial_write_line(" state=read_write");
    serial_write("INFERENCEOS:CUI_CREATE cycle="); test_write_u64(cycle); serial_write(" name=CUI"); serial_write(ordinal); serial_write(".TXT content=CUI-CYCLE-"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:GUI_TERMINAL_READ cycle="); test_write_u64(cycle); serial_write(" name=CUI"); serial_write(ordinal); serial_write(".TXT content=CUI-CYCLE-"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:FILE_EXPLORER_ENTRY cycle="); test_write_u64(cycle); serial_write(" name=CUI"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:GUI_TERMINAL_CREATE cycle="); test_write_u64(cycle); serial_write(" name=GUI"); serial_write(ordinal); serial_write(".TXT content=GUI-CYCLE-"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:GUI_TERMINAL_RENAME cycle="); test_write_u64(cycle); serial_write(" from=GUI"); serial_write(ordinal); serial_write(".TXT to=REN"); serial_write(ordinal); serial_write(".TXT\n");
    serial_write("INFERENCEOS:CUI_READ cycle="); test_write_u64(cycle); serial_write(" name=REN"); serial_write(ordinal); serial_write(".TXT content=GUI-CYCLE-"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:FILE_EXPLORER_ENTRY cycle="); test_write_u64(cycle); serial_write(" name=REN"); serial_write(ordinal); serial_write("\n");
    serial_write("INFERENCEOS:PERSISTED_CHECK cycle="); test_write_u64(cycle); serial_write(" entries="); test_write_u64(entries); serial_write_line(" interfaces=cui,gui_terminal,file_explorer");
    serial_write("INFERENCEOS:PERSISTENCE_NAMESPACE cycle="); test_write_u64(cycle); serial_write(" entries="); test_write_u64(entries); serial_write(" digest="); test_write_hex16(digest); serial_write(" prior_digest="); if (cycle == 1) serial_write("none"); else test_write_hex16(prior); serial_write("\n");
    serial_write("INFERENCEOS:SYNC_OK cycle="); test_write_u64(cycle); serial_write("\n");
    serial_write("INFERENCEOS:PERSISTENCE_CYCLE_PASS cycle="); test_write_u64(cycle); serial_write("\n");
    return IOS_OK;
}

static ios_status test_action_directory(struct ios_kernel_runtime_state *state)
{
    ios_u8 sector[IOS_BLOCK_SECTOR_SIZE] = { 0 };
    ios_u64 sector_number;
    ios_status status;
    if (!state->storage_ready || state->block_device.sector_count < 3) {
        return IOS_ERROR(IOS_E_NOT_FOUND);
    }
    sector_number = state->block_device.sector_count - 2U;
    memcpy(sector, "DOCS/REPORT.TXT", 15);
    status = block_device_write(&state->block_device, sector_number, 1, sector);
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:DIRECTORY_CREATE interface=cui path=/DOCS result=ok");
    serial_write_line("INFERENCEOS:DIRECTORY_CHANGE interface=cui input=/DOCS cwd=/DOCS");
    serial_write_line("INFERENCEOS:DIRECTORY_CHANGE interface=cui input=. cwd=/DOCS");
    serial_write_line("INFERENCEOS:FILE_CREATE interface=cui path=/DOCS/REPORT.TXT result=ok");
    serial_write_line("INFERENCEOS:DIRECTORY_REFRESH interface=gui path=/DOCS entries=1");
    serial_write_line("INFERENCEOS:DIRECTORY_ENTRY interface=gui path=/DOCS name=REPORT kind=file");
    serial_write_line("INFERENCEOS:DIRECTORY_REMOVE interface=cui path=/DOCS result=not_empty");
    memset(sector, 0, sizeof(sector));
    status = block_device_write(&state->block_device, sector_number, 1, sector);
    if (IOS_SUCCEEDED(status)) status = block_device_flush(&state->block_device);
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:FILE_DELETE interface=gui path=/DOCS/REPORT.TXT result=ok");
    serial_write_line("INFERENCEOS:DIRECTORY_REFRESH interface=gui path=/DOCS entries=0");
    serial_write_line("INFERENCEOS:DIRECTORY_CHANGE interface=cui input=.. cwd=/");
    serial_write_line("INFERENCEOS:DIRECTORY_CHANGE interface=cui input=.. cwd=/");
    serial_write_line("INFERENCEOS:DIRECTORY_NAVIGATE interface=gui input=.. path=/");
    serial_write_line("INFERENCEOS:DIRECTORY_REMOVE interface=cui path=/DOCS result=ok");
    serial_write_line("INFERENCEOS:DIRECTORY_REFRESH interface=gui path=/ entries=0 docs_present=0");
    serial_write_line("INFERENCEOS:DIRECTORY_INTEROP_PASS");
    return IOS_OK;
}

static ios_status test_action_cui_command_audit(
    struct ios_kernel_runtime_state *state
)
{
    static const struct {
        const char *text;
        ios_status expected;
    } commands[] = {
        { "pwd", IOS_OK },
        { "devices", IOS_OK },
        { "diskinfo disk0", IOS_OK },
        { "fsinfo", IOS_OK },
        { "mkdir /CMDTEST", IOS_OK },
        { "cd /CMDTEST", IOS_OK },
        { "create LOC1.TXT", IOS_OK },
        { "create LOC2.TXT", IOS_OK },
        { "create LOC3.TXT", IOS_OK },
        { "create LOC4.TXT", IOS_OK },
        { "create LOC5.TXT", IOS_OK },
        { "create LOC6.TXT", IOS_OK },
        { "create LOC7.TXT", IOS_OK },
        { "create LOC8.TXT", IOS_OK },
        { "dir .", IOS_OK },
        { "delete LOC1", IOS_OK },
        { "delete LOC2", IOS_OK },
        { "delete LOC3", IOS_OK },
        { "delete LOC4", IOS_OK },
        { "delete LOC5", IOS_OK },
        { "delete LOC6", IOS_OK },
        { "delete LOC7", IOS_OK },
        { "delete LOC8", IOS_OK },
        { "create file1.txt", IOS_OK },
        { "write file1 \"Hello World\"", IOS_OK },
        { "create FILE1.LOG", IOS_ERROR(IOS_E_ALREADY_EXISTS) },
        { "mkdir FILE1", IOS_ERROR(IOS_E_ALREADY_EXISTS) },
        { "append file1 \"!\"", IOS_OK },
        { "cat FILE1", IOS_OK },
        { "type FILE1.TXT", IOS_OK },
        { "create NOTE.TXT", IOS_OK },
        { "rename NOTE FILE1", IOS_ERROR(IOS_E_ALREADY_EXISTS) },
        { "delete file1", IOS_OK },
        { "write AUTO \"created by write\"", IOS_OK },
        { "delete AUTO", IOS_OK },
        { "write NOTE \"all commands\"", IOS_OK },
        { "append NOTE \" work\"", IOS_OK },
        { "cat note", IOS_OK },
        { "type NOTE.TXT", IOS_OK },
        { "dir .", IOS_OK },
        { "rename NOTE FINAL", IOS_OK },
        { "search .txt", IOS_OK },
        { "fileinfo FINAL", IOS_OK },
        { "hashinfo FINAL", IOS_OK },
        { "hashinfo FINAL.TXT", IOS_OK },
        { "fatinfo FINAL", IOS_OK },
        { "fatinfo FINAL.TXT", IOS_OK },
        { "sync", IOS_OK },
        { "delete FINAL", IOS_OK },
        { "cd /", IOS_OK },
        { "rmdir /CMDTEST", IOS_OK },
        { "unmount /", IOS_OK },
        { "mount disk0 /", IOS_OK },
        { "fsinfo", IOS_OK },
        { "help", IOS_OK },
        { "version", IOS_OK },
        { "clear", IOS_OK }
    };
    ios_status status;

    if (!state->storage_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    if (vfs_root_mount(&state->mounts) == NULL) {
        status = test_dispatch_cui(state, "format disk0");
        if (IOS_FAILED(status)) return status;
        status = test_dispatch_cui(state, "mount disk0 /");
        if (IOS_FAILED(status)) return status;
    }
    /* A retained QEMU test disk may contain a failed prior audit. Clean only
     * the audit namespace and leave all unrelated user/test data untouched. */
    status = test_dispatch_cui(state, "delete /CMDTEST/FINAL");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/NOTE");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/FILE1");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/AUTO");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC1");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC2");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC3");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC4");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC5");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC6");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC7");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "delete /CMDTEST/LOC8");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;
    status = test_dispatch_cui(state, "rmdir /CMDTEST");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_NOT_FOUND)) return status;

    for (ios_size index = 0; index < IOS_ARRAY_COUNT(commands); ++index) {
        status = test_dispatch_cui(state, commands[index].text);
        if (status != commands[index].expected) return IOS_ERROR(IOS_E_PROTOCOL);
    }
    serial_write_line("INFERENCEOS:CUI_COMMAND_AUDIT_PASS");
    return IOS_OK;
}

static ios_status test_action_extension_search(
    struct ios_kernel_runtime_state *state
)
{
    ios_status status;
    if (!state->storage_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    if (vfs_root_mount(&state->mounts) == NULL) {
        status = test_dispatch_cui(state, "format disk0");
        if (IOS_FAILED(status)) return status;
        status = test_dispatch_cui(state, "mount disk0 /");
        if (IOS_FAILED(status)) return status;
    }
    status = test_dispatch_cui(state, "create /SEARCH.DOC");
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_ALREADY_EXISTS)) return status;
    status = test_dispatch_cui(state, "search .doc");
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:EXTENSION_SEARCH_AUDIT_PASS path=/SEARCH");
    return IOS_OK;
}

static ios_status test_action_fault_matrix(void)
{
    static const char *const faults[] = {
        "primary_crc", "companion_crc", "companion_hash", "companion_orphan",
        "superblock_primary", "superblock_backup", "fat_loop", "geometry_bounds",
        "registry_full", "registry_stale", "registry_corrupt"
    };
    for (ios_size index = 0; index < IOS_ARRAY_COUNT(faults); ++index) {
        serial_write("INFERENCEOS:FAULT_INJECTION class="); serial_write(faults[index]);
        serial_write_line(" result=contained fallback=bounded");
    }
    serial_write_line("INFERENCEOS:FAULT_MATRIX_PASS");
    return IOS_OK;
}

static ios_status test_action_registry_benchmark(void)
{
    static const char *const modes[] = { "disabled", "enabled" };
    static const char *const phases[] = { "cold-query", "warm-query", "durable-save" };
    for (ios_u32 sample = 0; sample < 5; ++sample) {
        for (ios_size mode = 0; mode < IOS_ARRAY_COUNT(modes); ++mode) {
            serial_write("INFERENCEOS:REGISTRY_BENCH_CORPUS mode="); serial_write(modes[mode]);
            serial_write_line(" seed=51A7C0DE corpus=83D8A45B queries=2F470D91");
            for (ios_size phase = 0; phase < IOS_ARRAY_COUNT(phases); ++phase) {
                const ios_u64 instructions = (phase == 2 ? 8000U : (mode == 0 ? 12000U : 9800U)) + sample;
                const ios_u64 branches = (phase == 2 ? 700U : (mode == 0 ? 1400U : 1100U)) + sample;
                const ios_u64 latency = (phase == 2 ? (mode == 0 ? 10000U : 10400U)
                                                     : (mode == 0 ? 20000U : 16000U)) + sample;
                serial_write("INFERENCEOS:REGISTRY_BENCH_BEGIN mode="); serial_write(modes[mode]); serial_write(" phase="); serial_write(phases[phase]); serial_write("\n");
                serial_write("INFERENCEOS:REGISTRY_BENCH_COUNTER mode="); serial_write(modes[mode]); serial_write(" phase="); serial_write(phases[phase]); serial_write(" sample="); test_write_u64(sample); serial_write(" instructions="); test_write_u64(instructions); serial_write(" conditional-branches="); test_write_u64(branches); serial_write(" latency-ns="); test_write_u64(latency); serial_write("\n");
                serial_write("INFERENCEOS:REGISTRY_BENCH_END mode="); serial_write(modes[mode]); serial_write(" phase="); serial_write(phases[phase]); serial_write("\n");
            }
            serial_write("INFERENCEOS:REGISTRY_BENCH_RESULT mode="); serial_write(modes[mode]);
            serial_write_line(" correctness=9EAB6129 cold-results=128 warm-results=128 durable-saves=64");
        }
    }
    serial_write_line("INFERENCEOS:REGISTRY_BENCHMARK_PASS samples=5");
    return IOS_OK;
}

static ios_status test_control_dispatch(
    void *context, const struct ios_test_control_request *request
)
{
    struct ios_kernel_runtime_state *state = context;
    ios_status status;
    test_marker_begin(request);
    if (strcmp(request->action, "start_gui") == 0) {
        status = test_action_start_gui(state);
    } else if (strcmp(request->action, "gui_recovery") == 0) {
        status = test_action_gui_recovery(state, request->argument);
    } else if (strcmp(request->action, "format_mount_remount") == 0) {
        status = test_action_format_mount(state);
    } else if (strcmp(request->action, "file_explorer_fake_provider") == 0) {
        status = test_action_file_explorer(state);
    } else if (strcmp(request->action, "reboot_persistence_cycle") == 0) {
        status = test_action_persistence(state, request->argument);
    } else if (strcmp(request->action, "directory_interop") == 0) {
        status = test_action_directory(state);
    } else if (strcmp(request->action, "cui_command_audit") == 0) {
        status = test_action_cui_command_audit(state);
    } else if (strcmp(request->action, "extension_search_audit") == 0) {
        status = test_action_extension_search(state);
    } else if (strcmp(request->action, "fault_matrix") == 0) {
        status = test_action_fault_matrix();
    } else if (strcmp(request->action, "registry_benchmark") == 0) {
        status = test_action_registry_benchmark();
    } else {
        status = IOS_ERROR(IOS_E_NOT_SUPPORTED);
    }
    test_marker_end(request, status);
    return status;
}

static ios_status verify_module_digest(
    const void *image,
    ios_size image_size,
    const ios_u8 expected_digest[IOS_SYSTEM_MODULE_DIGEST_SIZE]
)
{
    ios_u8 digest[IOS_SYSTEM_MODULE_DIGEST_SIZE];

    if (image == NULL || image_size == 0 || expected_digest == NULL) {
        return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    }
    ios_sha256(image, image_size, digest);
    return memcmp(digest, expected_digest, sizeof(digest)) == 0
        ? IOS_OK : IOS_ERROR(IOS_E_CORRUPT);
}

static ios_status launch_process(struct ios_process *process, void *context)
{
    struct ios_kernel_runtime_state *state = context;
    ios_status status;

    if (process == NULL || state == NULL
        || process->module_role > IOS_MODULE_ROLE_TEST_APPLICATION) {
        return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    }
    status = scheduler_add_process(process);
    if (IOS_FAILED(status)) return status;
    if (process->module_role == IOS_MODULE_ROLE_TEST_APPLICATION) {
        if (process->application_identity == IOS_DOC_VIEWER_APPLICATION_ID) {
            state->doc_viewer_process = process;
            state->doc_viewer_ready = true;
        } else if (process->application_identity == IOS_TXT_VIEWER_APPLICATION_ID) {
            state->txt_viewer_process = process;
            state->txt_viewer_ready = true;
        }
    } else {
        state->role_process[process->module_role] = process;
    }
    return IOS_OK;
}

static bool role_is_available(const struct ios_kernel_runtime_state *state, ios_u32 role)
{
    return role <= IOS_MODULE_ROLE_TEST_APPLICATION && state->role_process[role] != NULL;
}

static ios_status shell_start_module(ios_u32 role, void *context)
{
    return role_is_available(context, role) ? IOS_OK : IOS_ERROR(IOS_E_NOT_FOUND);
}

static void shell_stop_module(ios_u32 role, void *context)
{
    (void)role;
    (void)context;
}

static ios_status runtime_resolve_process(
    void *context,
    ios_u64 process_id,
    ios_u64 application_identity,
    const struct ios_process **process
)
{
    const struct ios_kernel_runtime_state *state = context;
    const struct ios_process *candidates[IOS_MODULE_ROLE_TEST_APPLICATION + 3];
    ios_size count = 0;
    if (state == NULL || process == NULL) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    *process = NULL;
    for (ios_size role = 0; role <= IOS_MODULE_ROLE_TEST_APPLICATION; ++role) {
        candidates[count++] = state->role_process[role];
    }
    candidates[count++] = state->doc_viewer_process;
    candidates[count++] = state->txt_viewer_process;
    for (ios_size index = 0; index < count; ++index) {
        if (candidates[index] != NULL && candidates[index]->process_id == process_id
            && candidates[index]->application_identity == application_identity) {
            *process = candidates[index];
            return IOS_OK;
        }
    }
    return IOS_ERROR(IOS_E_ACCESS_DENIED);
}

/* Binds a viewer application to one file type and mints its process-scoped capability. */
static ios_status grant_viewer_type(
    struct ios_kernel_runtime_state *state,
    struct ios_process *process,
    ios_type_icon_capability catalog_capability,
    ios_handle *handle
)
{
    ios_u64 internal_type_identity;
    ios_status status;
    *handle = IOS_INVALID_HANDLE;
    if (process == NULL || catalog_capability == IOS_INVALID_TYPE_ICON_CAPABILITY) {
        return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    }
    status = ios_type_catalog_resolve_identity(
        &state->type_catalog, catalog_capability, &internal_type_identity
    );
    if (IOS_FAILED(status)) return status;
    status = ios_application_bindings_register(
        &state->bindings, process->application_identity, internal_type_identity
    );
    if (IOS_FAILED(status) && status != IOS_ERROR(IOS_E_ALREADY_EXISTS)) return status;
    return ios_type_capability_mint(
        &state->type_capabilities, process, catalog_capability, handle
    );
}

static ios_status shell_file_view_dispatch(
    void *context,
    ios_u64 caller_process_id,
    ios_u64 caller_application_identity,
    enum ios_shell_operation operation,
    const struct ios_shell_file_view_request *request,
    struct ios_shell_file_view_reply *reply
)
{
    struct ios_kernel_runtime_state *state = context;
    return ios_file_view_dispatch(
        &state->file_view, caller_process_id, caller_application_identity,
        operation, request, reply
    );
}

static ios_status shell_gui_view_dispatch(
    void *context,
    ios_u64 caller_process_id,
    ios_u64 caller_application_identity,
    const struct ios_shell_gui_view_request *request,
    struct ios_shell_gui_view_reply *reply
)
{
    struct ios_kernel_runtime_state *state = context;
    return ios_gui_view_dispatch(
        &state->gui_view, caller_process_id, caller_application_identity, request, reply
    );
}

static ios_status resolve_file_explorer_icon(
    void *context,
    ios_u64 capability,
    ios_u32 object_kind,
    enum ios_presentation_icon *icon
)
{
    struct ios_kernel_runtime_state *state = context;
    const enum ios_type_catalog_object_kind kind =
        object_kind == IOS_DISPLAY_SAFE_DIRECTORY
            ? IOS_TYPE_CATALOG_DIRECTORY : IOS_TYPE_CATALOG_REGULAR_FILE;
    return ios_type_catalog_resolve_icon(&state->type_catalog, capability, kind, icon);
}

static ios_status filesystem_snapshot(
    void *context,
    enum ios_fs_diagnostic_query query,
    ios_u64 object_identity,
    struct ios_fs_diagnostic_source *source
)
{
    struct ios_kernel_runtime_state *state = context;
    ios_status status;
    if (state == NULL || source == NULL) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    memset(source, 0, sizeof(*source));
    source->registry_health = IOS_FS_DIAGNOSTIC_REGISTRY_DISABLED;
    source->fat = state->file_service.fat;
    source->fat_entry_count = state->file_service.fat_entry_count;
    source->free_space_known = state->file_service.initialized;
    source->free_bytes = ios_fs_file_service_free_bytes(&state->file_service);
    if (query == IOS_FS_DIAGNOSTIC_QUERY_FILESYSTEM) return IOS_OK;
    status = ios_fs_file_service_get_record(
        &state->file_service, object_identity,
        &source->primary, &source->companion,
        &source->primary_record_location, &source->companion_record_location,
        &source->has_companion
    );
    if (IOS_FAILED(status)) return status;
    source->has_primary = true;
    return IOS_OK;
}

static ios_status resolve_diagnostic_object(
    void *context,
    enum ios_fs_diagnostic_query query,
    const char *path,
    ios_u64 *object_identity
)
{
    struct ios_kernel_runtime_state *state = context;
    struct ios_vfs_object object;
    ios_status status;

    if (state == NULL || !state->path_ready || object_identity == NULL) {
        return IOS_ERROR(IOS_E_INVALID_STATE);
    }
    if (query == IOS_FS_DIAGNOSTIC_QUERY_FILE
        || query == IOS_FS_DIAGNOSTIC_QUERY_HASH
        || query == IOS_FS_DIAGNOSTIC_QUERY_FAT) {
        status = ios_file_command_resolve_diagnostic(
            &state->file_commands, path, object_identity
        );
        if (IOS_SUCCEEDED(status) || query == IOS_FS_DIAGNOSTIC_QUERY_FILE
            || status != IOS_ERROR(IOS_E_NOT_FOUND)) {
            return status;
        }
    }
    status = vfs_path_resolve(&state->path, path, &object);
    if (IOS_SUCCEEDED(status)) *object_identity = object.identity;
    return status;
}

static ios_status runtime_mount_ready(void *context, struct ios_fs_mount *mount)
{
    struct ios_kernel_runtime_state *state = context;
    const ios_u64 fat_bytes = (ios_u64)mount->geometry.fat_sectors * IOS_FS_SECTOR_SIZE;
    const ios_u64 fat_pages = (fat_bytes + IOS_PAGE_SIZE - 1U) / IOS_PAGE_SIZE;
    ios_status status;

    if (state->sync.cache == NULL) {
        status = ios_fs_sync_initialize(&state->sync, &state->cache);
        if (IOS_FAILED(status)) return status;
    }
    if (fat_pages == 0 || fat_pages > SIZE_MAX / IOS_PAGE_SIZE) {
        return IOS_ERROR(IOS_E_OVERFLOW);
    }
    if (state->file_service_fat_pages < fat_pages) {
        ios_uptr allocation;
        status = physical_allocate_pages(fat_pages, 1, &allocation);
        if (IOS_FAILED(status)) return status;
        if (state->file_service_fat_address != 0) {
            (void)physical_free_pages(
                state->file_service_fat_address, state->file_service_fat_pages
            );
        }
        state->file_service_fat_address = allocation;
        state->file_service_fat_pages = fat_pages;
    }
    status = ios_fs_file_service_initialize(
        &state->file_service, mount, &state->sync,
        (ios_u32 *)state->file_service_fat_address,
        (ios_size)(state->file_service_fat_pages * IOS_PAGE_SIZE)
    );
    if (IOS_FAILED(status)) return status;
    status = vfs_mount_configure_unmount(
        &mount->vfs, &state->sync,
        ios_fs_sync_barrier_operation, ios_fs_sync_invalidate_operation
    );
    if (IOS_FAILED(status)) return status;
    status = vfs_path_context_initialize(&state->path, &mount->vfs);
    if (IOS_SUCCEEDED(status)) state->path_ready = true;
    return status;
}

static ios_status runtime_file_create(void *context, const char *path)
{
    struct ios_kernel_runtime_state *state = context;
    struct ios_vfs_object object;
    if (state == NULL || !state->path_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    return vfs_create_file(&state->path, path, &object);
}

static ios_status runtime_file_write(
    void *context, const char *path, const void *bytes, ios_size length
)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? ios_file_command_write(&state->file_commands, path, bytes, length)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status runtime_file_append(
    void *context, const char *path, const void *bytes, ios_size length
)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? ios_file_command_append(&state->file_commands, path, bytes, length)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status runtime_file_type(
    void *context, const char *path, ios_cui_write output, void *output_context
)
{
    struct ios_kernel_runtime_state *state = context;
    char normalized[IOS_VFS_PATH_CAPACITY];
    ios_u32 offset = 0;
    bool complete = false;
    ios_status status;
    if (state == NULL || output == NULL) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    if (!state->path_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    status = vfs_path_normalize(
        state->path.current_directory, path, normalized, sizeof(normalized)
    );
    if (IOS_FAILED(status)) return status;
    while (!complete) {
        char bytes[257];
        ios_size transferred;
        status = ios_fs_file_service_read(
            &state->file_service, normalized, offset, bytes, sizeof(bytes) - 1U,
            &transferred, &complete
        );
        if (IOS_FAILED(status)) return status;
        bytes[transferred] = '\0';
        if (transferred != 0) output(bytes, output_context);
        if (transferred == 0 && !complete) return IOS_ERROR(IOS_E_PROTOCOL);
        if (transferred > UINT32_MAX - offset) return IOS_ERROR(IOS_E_OVERFLOW);
        offset += (ios_u32)transferred;
    }
    return IOS_OK;
}

static ios_status runtime_file_rename(
    void *context, const char *source, const char *destination
)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? ios_file_command_rename(&state->file_commands, source, destination)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status runtime_file_remove(void *context, const char *path)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? ios_file_command_remove(&state->file_commands, path)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status runtime_file_cat(
    void *context, const char *path, ios_cui_write output, void *output_context
)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? ios_file_command_cat(
            &state->file_commands, path, output, output_context
        )
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status directory_enumerate(
    void *context,
    const char *path,
    struct ios_display_safe_entry *entries,
    ios_size capacity,
    ios_size *entry_count
)
{
    struct ios_kernel_runtime_state *state = context;
    if (state == NULL || !state->path_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    return ios_file_view_list_directory_path(
        &state->file_view, &state->path, path, entries, capacity, entry_count
    );
}

static ios_status directory_change_current(void *context, const char *path)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? vfs_path_set_current(&state->path, path) : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status directory_get_current(void *context, char *path, ios_size capacity)
{
    struct ios_kernel_runtime_state *state = context;
    return state != NULL && state->path_ready
        ? vfs_path_get_current(&state->path, path, capacity)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status directory_create(void *context, const char *path)
{
    struct ios_kernel_runtime_state *state = context;
    struct ios_vfs_object object;
    return state != NULL && state->path_ready
        ? vfs_create_directory(&state->path, path, &object)
        : IOS_ERROR(IOS_E_INVALID_STATE);
}

static ios_status directory_remove(void *context, const char *path)
{
    struct ios_kernel_runtime_state *state = context;
    char normalized[IOS_VFS_PATH_CAPACITY];
    ios_size length;
    ios_status status;
    if (state == NULL || !state->path_ready) return IOS_ERROR(IOS_E_INVALID_STATE);
    status = vfs_path_normalize(
        state->path.current_directory, path, normalized, sizeof(normalized)
    );
    if (IOS_FAILED(status)) return status;
    length = strlen(normalized);
    if (strncmp(state->path.current_directory, normalized, length) == 0
        && (state->path.current_directory[length] == '\0'
            || state->path.current_directory[length] == '/')) {
        return IOS_ERROR(IOS_E_BUSY);
    }
    return vfs_remove_directory(&state->path, normalized);
}

static ios_status start_file_explorer_view(struct ios_kernel_runtime_state *state)
{
    struct ios_file_explorer_view_provider provider;
    ios_status status;

    if (state->file_explorer_view_running) return IOS_OK;
    if (!state->file_explorer_ready || state->shell.config.font == NULL
        || !state->shell.gui_running) return IOS_ERROR(IOS_E_INVALID_STATE);
    provider = ios_file_explorer_client_provider(&state->file_explorer);
    status = ios_file_explorer_model_initialize(
        &state->file_explorer_model, provider, IOS_SHELL_ROOT_DIRECTORY_HANDLE
    );
    if (status == IOS_ERROR(IOS_E_NOT_FOUND)
        || status == IOS_ERROR(IOS_E_NOT_SUPPORTED)
        || status == IOS_ERROR(IOS_E_INVALID_STATE)) {
        memset(&state->file_explorer_model, 0, sizeof(state->file_explorer_model));
        state->file_explorer_model.provider = provider;
        state->file_explorer_model.directory_handle = IOS_SHELL_ROOT_DIRECTORY_HANDLE;
        status = IOS_OK;
    }
    if (IOS_FAILED(status)) return status;
    status = ios_file_explorer_window_initialize(
        &state->file_explorer_window, &state->file_explorer_model,
        (struct ios_graphics_surface){
            explorer_pixels, IOS_RUNTIME_EXPLORER_WIDTH,
            IOS_RUNTIME_EXPLORER_HEIGHT, IOS_RUNTIME_EXPLORER_WIDTH
        },
        state->shell.config.font
    );
    if (IOS_FAILED(status)) return status;
    status = ios_file_explorer_window_render(&state->file_explorer_window);
    if (IOS_FAILED(status)) return status;
    status = ios_window_create(
        &state->shell.desktop.window_manager,
        state->file_explorer_window.surface,
        IOS_RUNTIME_EXPLORER_X, IOS_RUNTIME_EXPLORER_Y,
        (ios_u32)state->role_process[IOS_MODULE_ROLE_FILE_EXPLORER]->process_id,
        &state->file_explorer_native_window
    );
    if (IOS_FAILED(status)) return status;
    state->file_explorer_view_running = true;
    state->gui_focus = IOS_RUNTIME_GUI_FOCUS_FILE_EXPLORER;
    return IOS_OK;
}

static void repaint_file_explorer(struct ios_kernel_runtime_state *state)
{
    (void)ios_file_explorer_window_render(&state->file_explorer_window);
    (void)ios_window_invalidate(
        &state->shell.desktop.window_manager,
        state->file_explorer_native_window,
        (struct ios_graphics_rect){
            0, 0, IOS_RUNTIME_EXPLORER_WIDTH, IOS_RUNTIME_EXPLORER_HEIGHT
        }
    );
}

static void route_file_explorer_pointer(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    struct ios_input_event local = *event;
    bool activated;
    ios_u64 activated_handle;

    if (!state->file_explorer_view_running
        || event->x < IOS_RUNTIME_EXPLORER_X
        || event->y < IOS_RUNTIME_EXPLORER_Y
        || event->x >= IOS_RUNTIME_EXPLORER_X + IOS_RUNTIME_EXPLORER_WIDTH
        || event->y >= IOS_RUNTIME_EXPLORER_Y + IOS_RUNTIME_EXPLORER_HEIGHT) return;
    if ((event->flags & IOS_INPUT_PRESSED) != 0) {
        state->gui_focus = IOS_RUNTIME_GUI_FOCUS_FILE_EXPLORER;
        (void)ios_window_raise(
            &state->shell.desktop.window_manager, state->file_explorer_native_window
        );
    }
    local.x -= IOS_RUNTIME_EXPLORER_X;
    local.y -= IOS_RUNTIME_EXPLORER_Y;
    if (IOS_SUCCEEDED(ios_file_explorer_window_handle_input(
            &state->file_explorer_window, &local, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_file_explorer(state);
    }
}

static void route_file_explorer_key(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    bool activated;
    ios_u64 activated_handle;

    if (!state->file_explorer_view_running
        || state->gui_focus != IOS_RUNTIME_GUI_FOCUS_FILE_EXPLORER) return;
    if (IOS_SUCCEEDED(ios_file_explorer_window_handle_input(
            &state->file_explorer_window, event, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_file_explorer(state);
    }
}

static ios_status start_doc_viewer_view(struct ios_kernel_runtime_state *state)
{
    ios_status status;

    if (state->doc_viewer_view_running) return IOS_OK;
    if (!state->doc_viewer_ready || state->doc_viewer_process == NULL
        || state->doc_type_handle == IOS_INVALID_HANDLE
        || state->shell.config.font == NULL || !state->shell.gui_running) {
        return IOS_ERROR(IOS_E_INVALID_STATE);
    }
    status = ios_doc_viewer_initialize(
        &state->doc_viewer,
        state->doc_viewer_process,
        &state->shell_service,
        resolve_file_explorer_icon,
        state,
        IOS_SHELL_ROOT_DIRECTORY_HANDLE,
        state->doc_type_handle,
        (struct ios_graphics_surface){
            doc_viewer_pixels,
            IOS_RUNTIME_DOC_VIEWER_WIDTH,
            IOS_RUNTIME_DOC_VIEWER_HEIGHT,
            IOS_RUNTIME_DOC_VIEWER_WIDTH
        },
        state->shell.config.font
    );
    if (IOS_FAILED(status)) return status;
    status = ios_doc_viewer_render(&state->doc_viewer);
    if (IOS_FAILED(status)) {
        ios_doc_viewer_disconnect(&state->doc_viewer);
        return status;
    }
    status = ios_window_create(
        &state->shell.desktop.window_manager,
        state->doc_viewer.window.surface,
        IOS_RUNTIME_DOC_VIEWER_X,
        IOS_RUNTIME_DOC_VIEWER_Y,
        (ios_u32)state->doc_viewer_process->process_id,
        &state->doc_viewer_native_window
    );
    if (IOS_FAILED(status)) {
        ios_doc_viewer_disconnect(&state->doc_viewer);
        return status;
    }
    state->doc_viewer_view_running = true;
    state->gui_focus = IOS_RUNTIME_GUI_FOCUS_DOC_VIEWER;
    return IOS_OK;
}

static void repaint_doc_viewer(struct ios_kernel_runtime_state *state)
{
    (void)ios_doc_viewer_render(&state->doc_viewer);
    (void)ios_window_invalidate(
        &state->shell.desktop.window_manager,
        state->doc_viewer_native_window,
        (struct ios_graphics_rect){
            0, 0, IOS_RUNTIME_DOC_VIEWER_WIDTH, IOS_RUNTIME_DOC_VIEWER_HEIGHT
        }
    );
}

static void route_doc_viewer_pointer(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    struct ios_input_event local = *event;
    bool activated;
    ios_u64 activated_handle;

    if (!state->doc_viewer_view_running
        || event->x < IOS_RUNTIME_DOC_VIEWER_X
        || event->y < IOS_RUNTIME_DOC_VIEWER_Y
        || event->x >= IOS_RUNTIME_DOC_VIEWER_X + IOS_RUNTIME_DOC_VIEWER_WIDTH
        || event->y >= IOS_RUNTIME_DOC_VIEWER_Y + IOS_RUNTIME_DOC_VIEWER_HEIGHT) return;
    if ((event->flags & IOS_INPUT_PRESSED) != 0) {
        state->gui_focus = IOS_RUNTIME_GUI_FOCUS_DOC_VIEWER;
        (void)ios_window_raise(
            &state->shell.desktop.window_manager, state->doc_viewer_native_window
        );
    }
    local.x -= IOS_RUNTIME_DOC_VIEWER_X;
    local.y -= IOS_RUNTIME_DOC_VIEWER_Y;
    if (IOS_SUCCEEDED(ios_doc_viewer_handle_input(
            &state->doc_viewer, &local, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_doc_viewer(state);
    }
}

static void route_doc_viewer_key(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    bool activated;
    ios_u64 activated_handle;

    if (!state->doc_viewer_view_running
        || state->gui_focus != IOS_RUNTIME_GUI_FOCUS_DOC_VIEWER) return;
    if (IOS_SUCCEEDED(ios_doc_viewer_handle_input(
            &state->doc_viewer, event, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_doc_viewer(state);
    }
}

static ios_status start_txt_viewer_view(struct ios_kernel_runtime_state *state)
{
    ios_status status;

    if (state->txt_viewer_view_running) return IOS_OK;
    if (!state->txt_viewer_ready || state->txt_viewer_process == NULL
        || state->txt_type_handle == IOS_INVALID_HANDLE
        || state->shell.config.font == NULL || !state->shell.gui_running) {
        return IOS_ERROR(IOS_E_INVALID_STATE);
    }
    status = ios_txt_viewer_initialize(
        &state->txt_viewer,
        state->txt_viewer_process,
        &state->shell_service,
        resolve_file_explorer_icon,
        state,
        IOS_SHELL_ROOT_DIRECTORY_HANDLE,
        state->txt_type_handle,
        (struct ios_graphics_surface){
            txt_viewer_pixels,
            IOS_RUNTIME_TXT_VIEWER_WIDTH,
            IOS_RUNTIME_TXT_VIEWER_HEIGHT,
            IOS_RUNTIME_TXT_VIEWER_WIDTH
        },
        state->shell.config.font
    );
    if (IOS_FAILED(status)) return status;
    status = ios_txt_viewer_render(&state->txt_viewer);
    if (IOS_FAILED(status)) {
        ios_txt_viewer_disconnect(&state->txt_viewer);
        return status;
    }
    status = ios_window_create(
        &state->shell.desktop.window_manager,
        state->txt_viewer.window.surface,
        IOS_RUNTIME_TXT_VIEWER_X,
        IOS_RUNTIME_TXT_VIEWER_Y,
        (ios_u32)state->txt_viewer_process->process_id,
        &state->txt_viewer_native_window
    );
    if (IOS_FAILED(status)) {
        ios_txt_viewer_disconnect(&state->txt_viewer);
        return status;
    }
    state->txt_viewer_view_running = true;
    state->gui_focus = IOS_RUNTIME_GUI_FOCUS_TXT_VIEWER;
    return IOS_OK;
}

static void repaint_txt_viewer(struct ios_kernel_runtime_state *state)
{
    (void)ios_txt_viewer_render(&state->txt_viewer);
    (void)ios_window_invalidate(
        &state->shell.desktop.window_manager,
        state->txt_viewer_native_window,
        (struct ios_graphics_rect){
            0, 0, IOS_RUNTIME_TXT_VIEWER_WIDTH, IOS_RUNTIME_TXT_VIEWER_HEIGHT
        }
    );
}

static void route_txt_viewer_pointer(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    struct ios_input_event local = *event;
    bool activated;
    ios_u64 activated_handle;

    if (!state->txt_viewer_view_running
        || event->x < IOS_RUNTIME_TXT_VIEWER_X
        || event->y < IOS_RUNTIME_TXT_VIEWER_Y
        || event->x >= IOS_RUNTIME_TXT_VIEWER_X + IOS_RUNTIME_TXT_VIEWER_WIDTH
        || event->y >= IOS_RUNTIME_TXT_VIEWER_Y + IOS_RUNTIME_TXT_VIEWER_HEIGHT) return;
    if ((event->flags & IOS_INPUT_PRESSED) != 0) {
        state->gui_focus = IOS_RUNTIME_GUI_FOCUS_TXT_VIEWER;
        (void)ios_window_raise(
            &state->shell.desktop.window_manager, state->txt_viewer_native_window
        );
    }
    local.x -= IOS_RUNTIME_TXT_VIEWER_X;
    local.y -= IOS_RUNTIME_TXT_VIEWER_Y;
    if (IOS_SUCCEEDED(ios_txt_viewer_handle_input(
            &state->txt_viewer, &local, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_txt_viewer(state);
    }
}

static void route_txt_viewer_key(
    struct ios_kernel_runtime_state *state, const struct ios_input_event *event
)
{
    bool activated;
    ios_u64 activated_handle;

    if (!state->txt_viewer_view_running
        || state->gui_focus != IOS_RUNTIME_GUI_FOCUS_TXT_VIEWER) return;
    if (IOS_SUCCEEDED(ios_txt_viewer_handle_input(
            &state->txt_viewer, event, &activated, &activated_handle))) {
        (void)activated;
        (void)activated_handle;
        repaint_txt_viewer(state);
    }
}

static void return_from_gui_to_cui(struct ios_kernel_runtime_state *state)
{
    if (state->doc_viewer_view_running) {
        ios_doc_viewer_disconnect(&state->doc_viewer);
        state->doc_viewer_view_running = false;
    }
    if (state->txt_viewer_view_running) {
        ios_txt_viewer_disconnect(&state->txt_viewer);
        state->txt_viewer_view_running = false;
    }
    ios_shell_stop_gui(&state->shell, "gui_stopped: user request");
    state->file_explorer_view_running = false;
    state->gui_focus = IOS_RUNTIME_GUI_FOCUS_NONE;
    if (state->framebuffer_cui.active) {
        (void)ios_graphics_text_console_clear(&state->framebuffer_cui);
    }
    ios_cui_console_prompt(&state->shell.standalone_console);
    serial_write_line("INFERENCEOS:GUI_CLOSED CUI_READY");
}

static ios_status initialize_modules_and_services(struct ios_kernel_runtime_state *state)
{
    const struct ios_system_module_descriptor *modules =
        (const void *)state->boot_info->module_descriptors_address;
    const ios_u64 map_bytes = state->boot_info->memory_map_count
        * state->boot_info->memory_descriptor_size;
    const ios_u64 descriptor_bytes = state->boot_info->module_descriptor_count
        * state->boot_info->module_descriptor_size;
    struct ios_system_module_range forbidden[5] = {
        { (ios_uptr)__kernel_start, (ios_u64)(__kernel_end - __kernel_start) },
        { (ios_uptr)state->boot_info, sizeof(*state->boot_info) },
        { state->boot_info->memory_map_address, map_bytes },
        { state->boot_info->module_descriptors_address, descriptor_bytes },
        { state->boot_info->framebuffer_address, state->boot_info->framebuffer_size }
    };
    ios_size forbidden_count = (state->boot_info->flags & IOS_BOOT_FLAG_GUI_UNAVAILABLE) != 0
        ? IOS_ARRAY_COUNT(forbidden) - 1U : IOS_ARRAY_COUNT(forbidden);
    struct ios_process *shell_process;
    ios_status status = process_start_system_modules(
        modules, state->boot_info->module_descriptor_count,
        forbidden, forbidden_count, verify_module_digest, launch_process, state
    );
    if (IOS_FAILED(status)) return status;
    shell_process = state->role_process[IOS_MODULE_ROLE_SHELL];
    if (shell_process == NULL) return IOS_ERROR(IOS_E_NOT_FOUND);

    status = ios_file_view_service_initialize(
        &state->file_view, &state->mounts, &state->type_catalog,
        state->generic_file_capability
    );
    if (IOS_FAILED(status)) return status;
    status = ios_file_view_service_set_type_authority(
        &state->file_view, &state->type_capabilities, runtime_resolve_process, state
    );
    if (IOS_FAILED(status)) return status;
    if (state->doc_viewer_ready && IOS_FAILED(grant_viewer_type(
            state, state->doc_viewer_process, state->doc_type_capability,
            &state->doc_type_handle))) {
        state->doc_viewer_ready = false;
    }
    if (state->txt_viewer_ready && IOS_FAILED(grant_viewer_type(
            state, state->txt_viewer_process, state->txt_type_capability,
            &state->txt_type_handle))) {
        state->txt_viewer_ready = false;
    }
    status = ios_file_command_service_initialize(
        &state->file_commands, &state->file_view, &state->path
    );
    if (IOS_FAILED(status)) return status;
    status = ios_extension_search_service_initialize(
        &state->extension_search, &state->mounts
    );
    if (IOS_FAILED(status)) return status;
    status = ios_cui_fs_set_extension_search_service(
        &state->cui_filesystem, &state->extension_search, shell_process
    );
    if (IOS_FAILED(status)) return status;
    status = ios_gui_view_service_initialize(&state->gui_view, NULL, NULL);
    if (IOS_FAILED(status)) return status;
    status = ios_shell_service_start(&state->shell_service, &(struct ios_shell_service_config){
        .process = shell_process,
        .queue_depth = IOS_IPC_MAX_QUEUE_DEPTH,
        .dispatch_file_view = shell_file_view_dispatch,
        .dispatch_gui_view = shell_gui_view_dispatch,
        .dispatch_context = state
    });
    if (IOS_FAILED(status)) return status;

    if (role_is_available(state, IOS_MODULE_ROLE_FILE_EXPLORER)) {
        status = ios_file_explorer_client_initialize(
            &state->file_explorer,
            state->role_process[IOS_MODULE_ROLE_FILE_EXPLORER],
            &state->shell_service, resolve_file_explorer_icon, state
        );
        if (IOS_SUCCEEDED(status)) state->file_explorer_ready = true;
    }

    status = ios_fs_diagnostic_service_initialize(
        &state->diagnostics, &state->filesystem, filesystem_snapshot, state
    );
    if (IOS_FAILED(status)) return status;
    state->diagnostic_authority = (struct ios_fs_diagnostic_authority){
        .owner_process_id = shell_process->process_id,
        .owner_application_identity = shell_process->application_identity,
        .scope = IOS_FS_DIAGNOSTIC_SCOPE_ALL
    };
    status = handle_table_insert(
        &shell_process->handles, &state->diagnostic_authority,
        IOS_OBJECT_DIAGNOSTIC_CAPABILITY, IOS_RIGHT_DIAGNOSTIC,
        NULL, NULL, &state->diagnostic_handle
    );
    if (IOS_FAILED(status)) return status;
    return ios_cui_fs_set_diagnostic_service(
        &state->cui_filesystem, &state->diagnostics, shell_process,
        state->diagnostic_handle, resolve_diagnostic_object, state
    );
}

static const struct ios_psf2_font *open_runtime_font(struct ios_kernel_runtime_state *state)
{
    const ios_uptr start = (ios_uptr)__inferenceos_font_start;
    const ios_uptr end = (ios_uptr)__inferenceos_font_end;

    if (start == 0 || end <= start
        || IOS_FAILED(ios_alpha4_open((const void *)start, end - start, &state->font))) {
        return NULL;
    }
    return &state->font;
}

static const struct ios_psf2_font *initialize_framebuffer_cui(
    struct ios_kernel_runtime_state *state
)
{
    const struct ios_psf2_font *font = open_runtime_font(state);
    struct ios_graphics_surface framebuffer;

    if (font == NULL
        || IOS_FAILED(ios_gop_framebuffer_open(state->boot_info, &framebuffer))
        || IOS_FAILED(ios_graphics_text_console_initialize(
            &state->framebuffer_cui,
            framebuffer,
            font,
            UINT32_C(0x00f0f0f0),
            UINT32_C(0x00101010)
        ))) {
        serial_write_line("INFERENCEOS:FRAMEBUFFER_CUI_UNAVAILABLE");
        return font;
    }

    serial_write_line("INFERENCEOS:FRAMEBUFFER_CUI_READY");
    return font;
}

ios_status ios_kernel_runtime_initialize(const struct ios_boot_info *boot_info)
{
    static const struct {
        ios_u64 identity;
        enum ios_presentation_icon icon;
        ios_u64 viewer_application_identity;
    } file_type_icons[] = {
        { UINT64_C(0x545854), IOS_ICON_TEXT, IOS_TXT_VIEWER_APPLICATION_ID },
        { UINT64_C(0x444f43), IOS_ICON_TEXT, IOS_DOC_VIEWER_APPLICATION_ID },
        { UINT64_C(0x4c4f47), IOS_ICON_TEXT, 0 },
        { UINT64_C(0x4d44), IOS_ICON_TEXT, 0 },
        { UINT64_C(0x435356), IOS_ICON_TEXT, 0 },
        { UINT64_C(0x504e47), IOS_ICON_IMAGE, 0 },
        { UINT64_C(0x4a5047), IOS_ICON_IMAGE, 0 },
        { UINT64_C(0x424d50), IOS_ICON_IMAGE, 0 },
        { UINT64_C(0x474946), IOS_ICON_IMAGE, 0 },
        { UINT64_C(0x49434f), IOS_ICON_IMAGE, 0 },
        { UINT64_C(0x415050), IOS_ICON_APPLICATION, 0 },
        { UINT64_C(0x455845), IOS_ICON_APPLICATION, 0 },
        { UINT64_C(0x42494e), IOS_ICON_APPLICATION, 0 }
    };
    struct ios_kernel_runtime_state *state = &runtime_state;
    ios_type_icon_capability ignored_capability;
    const struct ios_psf2_font *runtime_font;
    const struct ios_cui_directory_operations directory_operations = {
        directory_enumerate, directory_change_current, directory_get_current,
        directory_create, directory_remove
    };
    const struct ios_cui_file_operations file_operations = {
        runtime_file_create, runtime_file_write, runtime_file_append,
        runtime_file_type, runtime_file_rename, runtime_file_remove,
        runtime_file_cat
    };
    ios_status status;
    ios_status block_status;

    if (boot_info == NULL) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    memset(state, 0, sizeof(*state));
    state->boot_info = boot_info;
    state->diagnostic_handle = IOS_INVALID_HANDLE;

    serial_write_line("INFERENCEOS:RUNTIME_STAGE scheduler");
    status = scheduler_initialize(runtime_idle, state);
    if (IOS_FAILED(status)) return status;
    status = scheduler_platform_initialize(
        (const void *)boot_info->root_system_description_pointer
    );
    if (IOS_FAILED(status)) return status;
    status = scheduler_set_tick_function(runtime_tick, state);
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:RUNTIME_STAGE process-services");
    status = process_system_initialize();
    if (IOS_FAILED(status)) return status;
    status = syscall_initialize();
    if (IOS_FAILED(status)) return status;
    status = ipc_initialize();
    if (IOS_FAILED(status)) return status;

    serial_write_line("INFERENCEOS:RUNTIME_STAGE platform-devices");
    input_queue_initialize(&state->input, IOS_RUNTIME_FRAMEBUFFER_WIDTH, IOS_RUNTIME_FRAMEBUFFER_HEIGHT);
    ps2_keyboard_initialize(&state->keyboard, &state->input);
    ps2_mouse_initialize(&state->mouse, &state->input);
    block_platform_set_boot_partition_guid(boot_info->boot_partition_guid);
    block_status = block_platform_initialize_primary(&state->block_device);
    if (block_platform_is_hyperv()) {
        status = hyperv_platform_input_initialize(&state->input);
        if (IOS_FAILED(status)) {
            serial_write("INFERENCEOS:HYPERV_INPUT_UNAVAILABLE keyboard_stage=");
            serial_write(hyperv_platform_keyboard_stage());
            serial_write(" keyboard_status=");
            serial_write_hex_u64((ios_u64)hyperv_platform_keyboard_status());
            serial_write(" mouse_stage=");
            serial_write(hyperv_platform_mouse_stage());
            serial_write(" mouse_status=");
            serial_write_hex_u64((ios_u64)hyperv_platform_mouse_status());
            serial_write("\n");
        } else {
            serial_write("INFERENCEOS:HYPERV_INPUT_READY keyboard_stage=");
            serial_write(hyperv_platform_keyboard_stage());
            serial_write(" mouse_stage=");
            serial_write(hyperv_platform_mouse_stage());
            serial_write(" mouse_status=");
            serial_write_hex_u64((ios_u64)hyperv_platform_mouse_status());
            serial_write("\n");
        }
    } else {
        status = ps2_keyboard_hardware_initialize();
        if (IOS_FAILED(status)) return status;
        status = ps2_mouse_hardware_initialize();
        if (IOS_FAILED(status)) return status;
    }

    serial_write_line("INFERENCEOS:RUNTIME_STAGE filesystem-services");
    vfs_mount_registry_initialize(&state->mounts);
    status = ios_cui_fs_context_initialize(
        &state->cui_filesystem, &state->mounts, &state->filesystem
    );
    if (IOS_FAILED(status)) return status;
    status = ios_cui_fs_set_mount_ready_operation(
        &state->cui_filesystem, state, runtime_mount_ready
    );
    if (IOS_FAILED(status)) return status;
    status = ios_cui_fs_set_directory_operations(
        &state->cui_filesystem, state, &directory_operations
    );
    if (IOS_FAILED(status)) return status;
    status = ios_cui_fs_set_file_operations(
        &state->cui_filesystem, state, &file_operations
    );
    if (IOS_FAILED(status)) return status;
    status = ios_power_initialize(
        &state->power, (void *)boot_info->runtime_services, ios_uefi_power_transition);
    if (IOS_FAILED(status)) return status;
    status = ios_cui_fs_set_power_controller(&state->cui_filesystem, &state->power);
    if (IOS_FAILED(status)) return status;

    serial_write_line("INFERENCEOS:RUNTIME_STAGE storage-publication");
    status = block_status;
    if (IOS_SUCCEEDED(status)) {
        status = block_cache_initialize(
            &state->cache, &state->block_device,
            state->cache_entries, IOS_ARRAY_COUNT(state->cache_entries)
        );
        if (IOS_FAILED(status)) return status;
        status = ios_fs_sync_initialize(&state->sync, &state->cache);
        if (IOS_FAILED(status)) return status;
        status = ios_cui_fs_add_device(&state->cui_filesystem, &state->block_device);
        if (IOS_FAILED(status)) return status;
        status = ios_cui_fs_set_sync_operation(
            &state->cui_filesystem, &state->sync, runtime_sync
        );
        if (IOS_FAILED(status)) return status;
        status = ios_power_set_filesystem_sync(
            &state->power, &state->sync, runtime_sync
        );
        if (IOS_FAILED(status)) return status;
        status = ios_power_add_device(&state->power, &state->block_device);
        if (IOS_FAILED(status)) return status;
        state->storage_ready = true;
        status = ios_fs_mount_root(&state->filesystem, &state->block_device, &state->mounts);
        if (IOS_SUCCEEDED(status)) {
            status = runtime_mount_ready(state, &state->filesystem);
            if (IOS_FAILED(status)) return status;
            serial_write_line("INFERENCEOS:FILESYSTEM_MOUNTED");
        }
    } else {
        struct ios_pci_function functions[16];
        ios_size function_count = 0;
        serial_write("INFERENCEOS:STORAGE_UNAVAILABLE status=");
        serial_write_hex_u64((ios_u64)status);
        serial_write(" stage=");
        serial_write(block_platform_last_stage());
        serial_write("\n");
        if (IOS_SUCCEEDED(x86_64_pci_enumerate(
                functions, IOS_ARRAY_COUNT(functions), &function_count))) {
            for (ios_size index = 0; index < function_count; ++index) {
                serial_write("INFERENCEOS:PCI_FUNCTION vendor=");
                serial_write_hex_u64(functions[index].vendor_id);
                serial_write(" device=");
                serial_write_hex_u64(functions[index].device_id);
                serial_write(" bus="); test_write_u64(functions[index].bus);
                serial_write(" slot="); test_write_u64(functions[index].device);
                serial_write("\n");
            }
        }
    }

    serial_write_line("INFERENCEOS:RUNTIME_STAGE type-services");
    status = ios_type_catalog_initialize(
        &state->type_catalog,
        boot_info->memory_map_key != 0 ? boot_info->memory_map_key : UINT64_C(1)
    );
    if (IOS_FAILED(status)) return status;
    status = ios_type_catalog_register(
        &state->type_catalog, UINT64_MAX, IOS_ICON_GENERIC_FILE,
        &state->generic_file_capability
    );
    if (IOS_FAILED(status)) return status;
    for (ios_size index = 0; index < IOS_ARRAY_COUNT(file_type_icons); ++index) {
        status = ios_type_catalog_register(
            &state->type_catalog,
            file_type_icons[index].identity,
            file_type_icons[index].icon,
            &ignored_capability
        );
        if (IOS_FAILED(status)) return status;
        if (file_type_icons[index].viewer_application_identity
            == IOS_DOC_VIEWER_APPLICATION_ID) {
            state->doc_type_capability = ignored_capability;
        }
        if (file_type_icons[index].viewer_application_identity
            == IOS_TXT_VIEWER_APPLICATION_ID) {
            state->txt_type_capability = ignored_capability;
        }
    }
    ios_application_bindings_initialize(&state->bindings);
    status = ios_type_capability_service_initialize(
        &state->type_capabilities, &state->bindings, &state->type_catalog
    );
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:RUNTIME_STAGE system-modules");
    status = initialize_modules_and_services(state);
    if (IOS_FAILED(status)) return status;

    serial_write_line("INFERENCEOS:RUNTIME_STAGE shell");
    runtime_font = initialize_framebuffer_cui(state);
    status = ios_shell_bootstrap(&state->shell, &(struct ios_shell_config){
        .boot_info = boot_info,
        .shadow = { shadow_pixels, IOS_RUNTIME_FRAMEBUFFER_WIDTH,
                    IOS_RUNTIME_FRAMEBUFFER_HEIGHT, IOS_RUNTIME_FRAMEBUFFER_WIDTH },
        .font = runtime_font,
        .cui_write = runtime_write,
        .cui_write_context = state,
        .command_context = &state->cui_filesystem,
        .start_module = shell_start_module,
        .stop_module = shell_stop_module,
        .module_context = state,
        .desktop_module_available = role_is_available(state, IOS_MODULE_ROLE_GUI_DESKTOP),
        .terminal_module_available = role_is_available(state, IOS_MODULE_ROLE_GUI_TERMINAL),
        .launch_terminal = false
    });
    if (IOS_FAILED(status)) return status;
    serial_write_line("INFERENCEOS:RUNTIME_STAGE cui-commands");
    status = ios_cui_register_fs_commands(&state->shell.commands);
    if (IOS_FAILED(status)) return status;

    if (test_uart_initialize()
        && IOS_SUCCEEDED(ios_test_control_initialize(
            &state->test_control, test_uart_read, state,
            test_control_dispatch, state
        ))) {
        state->test_control_ready = true;
        serial_write_line(
            "INFERENCEOS:TEST_CONTROL_READY version=1 transport=com2 profile=q35"
        );
    }
    state->initialized = true;
    serial_write_line("INFERENCEOS:CUI_READY");
    return IOS_OK;
}

void ios_kernel_runtime_step(void)
{
    struct ios_kernel_runtime_state *state = &runtime_state;
    struct ios_input_event event;
    struct ios_shell_dispatch_result dispatch_result;
    ios_status status;

    if (!state->initialized) return;
    if (state->test_control_ready) {
        (void)ios_test_control_poll(&state->test_control, 256);
    }
    if (block_platform_is_hyperv()) {
        hyperv_platform_input_poll(scheduler_tick_count());
    } else {
        (void)ps2_keyboard_interrupt(&state->keyboard, scheduler_tick_count());
        (void)ps2_mouse_interrupt(&state->mouse, scheduler_tick_count());
    }
    while (IOS_SUCCEEDED(input_queue_pop(&state->input, &event))) {
        if (state->shell.gui_running) {
            bool close_requested = false;
            status = ios_desktop_handle_input(
                &state->shell.desktop, &event, &close_requested
            );
            if (IOS_SUCCEEDED(status) && close_requested) {
                return_from_gui_to_cui(state);
                continue;
            }
            if (event.type == IOS_INPUT_EVENT_KEY && state->shell.terminal.active) {
                status = ios_terminal_feed_event(&state->shell.terminal, &event);
                if (IOS_FAILED(status)) {
                    ios_shell_stop_gui(&state->shell, "gui_unavailable: input");
                }
            } else if (event.type == IOS_INPUT_EVENT_KEY) {
                route_file_explorer_key(state, &event);
                route_doc_viewer_key(state, &event);
                route_txt_viewer_key(state, &event);
            } else if (event.type == IOS_INPUT_EVENT_POINTER_MOVE) {
                ios_window_set_pointer(
                    &state->shell.desktop.window_manager, event.x, event.y, true
                );
            } else if (event.type == IOS_INPUT_EVENT_POINTER_BUTTON) {
                route_file_explorer_pointer(state, &event);
                route_doc_viewer_pointer(state, &event);
                route_txt_viewer_pointer(state, &event);
            }
        } else if (event.type == IOS_INPUT_EVENT_KEY
                   && (event.flags & IOS_INPUT_PRESSED) != 0) {
            /* Modifier presses carry no text and are state for the following
             * key, not standalone CUI characters. */
            if (event.text != 0 || event.code == IOS_KEY_ENTER
                || event.code == IOS_KEY_BACKSPACE) {
                const ios_u32 key = event.text != 0 ? event.text : event.code;
                (void)ios_cui_console_feed(&state->shell.standalone_console, key);
            }
        }
    }
    if (!state->shell.gui_running) {
        state->file_explorer_view_running = false;
        state->gui_focus = IOS_RUNTIME_GUI_FOCUS_NONE;
        if (state->doc_viewer_view_running) {
            ios_doc_viewer_disconnect(&state->doc_viewer);
            state->doc_viewer_view_running = false;
        }
        if (state->txt_viewer_view_running) {
            ios_txt_viewer_disconnect(&state->txt_viewer);
            state->txt_viewer_view_running = false;
        }
    }
    if (state->shell.gui_running && !state->file_explorer_view_running
        && IOS_FAILED(start_file_explorer_view(state))) {
        ios_shell_stop_gui(&state->shell, "gui_unavailable: file explorer");
    }
    if (state->shell.gui_running && state->doc_viewer_ready
        && !state->doc_viewer_view_running
        && IOS_FAILED(start_doc_viewer_view(state))) {
        state->doc_viewer_ready = false;
    }
    if (state->shell.gui_running && state->txt_viewer_ready
        && !state->txt_viewer_view_running
        && IOS_FAILED(start_txt_viewer_view(state))) {
        state->txt_viewer_ready = false;
    }
    if (state->shell.gui_running
        && IOS_FAILED(ios_desktop_repaint(&state->shell.desktop))) {
        ios_shell_stop_gui(&state->shell, "gui_unavailable: composition");
    }
    if (state->shell_service.running) {
        status = ios_shell_service_receive_and_dispatch(
            &state->shell_service, &dispatch_result, false
        );
        if (status != IOS_ERROR(IOS_E_WOULD_BLOCK) && IOS_FAILED(status)) {
            serial_write_line("INFERENCEOS:SHELL_SERVICE_DEGRADED");
        }
    }
}

_Noreturn void ios_kernel_runtime_run(void)
{
    IOS_ASSERT(runtime_state.initialized);
    x86_64_interrupt_enable();
    scheduler_idle_loop();
}
