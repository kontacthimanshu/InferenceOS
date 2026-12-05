#include <inferenceos/test.h>

#include <inferenceos/block.h>
#include <inferenceos/file_view.h>

#include <string.h>

enum {
    TEXT_TYPE = UINT64_C(0x545854),
    IMAGE_TYPE = UINT64_C(0x504e47)
};

#define TEXT_PREFILTER UINT64_C(0xe771f04f)
#define IMAGE_PREFILTER UINT64_C(0xaceadefc)

enum {
    CALLER_PROCESS = 41,
    CALLER_APPLICATION = 43,
    OTHER_PROCESS = 51,
    OTHER_APPLICATION = 53
};

static struct ios_application_binding_registry g_bindings;
static struct ios_type_capability_service g_type_capabilities;
static struct ios_process g_process;
static struct ios_process g_other_process;
static ios_handle g_text_handle;
static ios_handle g_image_handle;

ios_u64 x86_64_interrupt_save_disable(void)
{
    return 0;
}

void x86_64_interrupt_restore(ios_u64 previous_flags)
{
    (void)previous_flags;
}

static ios_status resolve_process(
    void *context,
    ios_u64 process_id,
    ios_u64 application_identity,
    const struct ios_process **process
)
{
    const struct ios_process *candidates[] = { &g_process, &g_other_process };
    (void)context;
    for (ios_size index = 0; index < IOS_ARRAY_COUNT(candidates); ++index) {
        if (candidates[index]->process_id == process_id
            && candidates[index]->application_identity == application_identity) {
            *process = candidates[index];
            return IOS_OK;
        }
    }
    return IOS_ERROR(IOS_E_ACCESS_DENIED);
}

static void initialize_process(
    struct ios_process *process, ios_u64 process_id, ios_u64 application_identity
)
{
    *process = (struct ios_process){
        .process_id = process_id,
        .application_identity = application_identity,
        .state = IOS_PROCESS_RUNNABLE
    };
    IOS_TEST_ASSERT_STATUS(handle_table_initialize(&process->handles, process_id), IOS_OK);
}

struct fake_directory {
    struct ios_vfs_directory_entry entries[4];
    struct ios_vfs_directory_entry nested_entries[4];
    ios_size entry_count;
    ios_size nested_entry_count;
    ios_size calls;
    bool force_truncated;
};

static struct ios_vfs_directory_entry make_entry(
    const char *name,
    ios_u64 identity,
    ios_u64 type_identity,
    ios_u64 type_prefilter,
    enum ios_vfs_object_kind kind
)
{
    struct ios_vfs_directory_entry entry = {
        .object_identity = identity,
        .internal_type_identity = type_identity,
        .type_prefilter = kind == IOS_VFS_OBJECT_REGULAR_FILE ? type_prefilter : 0,
        .byte_size = kind == IOS_VFS_OBJECT_REGULAR_FILE ? 64 : 0,
        .allowed_operations = kind == IOS_VFS_OBJECT_DIRECTORY
            ? IOS_VFS_FILE_ENUMERATE : IOS_VFS_FILE_OPEN,
        .kind = kind
    };
    memcpy(entry.display_base_name, name, strlen(name) + 1U);
    return entry;
}

static ios_status enumerate_directory(
    void *context,
    ios_u64 directory_identity,
    ios_u64 continuation,
    struct ios_vfs_directory_entry *entries,
    ios_size capacity,
    ios_size *entry_count,
    ios_u64 *next_continuation
)
{
    struct fake_directory *directory = context;
    const struct ios_vfs_directory_entry *source_entries;
    ios_size source_count;
    ios_size source = (ios_size)continuation;
    ++directory->calls;
    if (directory_identity == IOS_VFS_ROOT_OBJECT_ID) {
        source_entries = directory->entries;
        source_count = directory->entry_count;
    } else if (directory_identity == 13) {
        source_entries = directory->nested_entries;
        source_count = directory->nested_entry_count;
    } else {
        return IOS_ERROR(IOS_E_NOT_FOUND);
    }
    if (source > source_count) return IOS_ERROR(IOS_E_NOT_FOUND);
    *entry_count = 0;
    while (source < source_count && *entry_count < capacity) {
        entries[(*entry_count)++] = source_entries[source++];
    }
    *next_continuation = source < source_count
        || (directory_identity == IOS_VFS_ROOT_OBJECT_ID && directory->force_truncated)
        ? source : 0;
    return IOS_OK;
}

static ios_status lookup_directory(
    void *context,
    ios_u64 directory_identity,
    const char *component,
    ios_size component_length,
    struct ios_vfs_object *object
)
{
    (void)context;
    if (object == NULL) return IOS_ERROR(IOS_E_INVALID_ARGUMENT);
    if (directory_identity != IOS_VFS_ROOT_OBJECT_ID
        || component_length != sizeof("DOCS.ARC") - 1U
        || memcmp(component, "DOCS.ARC", component_length) != 0) {
        return IOS_ERROR(IOS_E_NOT_FOUND);
    }
    *object = (struct ios_vfs_object){ 13, IOS_VFS_OBJECT_DIRECTORY, 0 };
    return IOS_OK;
}

static void initialize_stack(
    struct fake_directory *directory,
    struct ios_block_device *device,
    struct ios_vfs_object *root,
    struct ios_vfs_mount *mount,
    struct ios_vfs_mount_registry *registry,
    struct ios_type_catalog *catalog,
    struct ios_file_view_service *service,
    ios_type_icon_capability *text_capability,
    ios_type_icon_capability *image_capability
)
{
    ios_type_icon_capability generic_capability;
    *directory = (struct fake_directory){
        .entries = {
            make_entry("REPORT", 7, TEXT_TYPE, TEXT_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE),
            make_entry("CHART", 9, IMAGE_TYPE, IMAGE_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE),
            make_entry("NOTES", 11, TEXT_TYPE, TEXT_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE),
            make_entry("DOCS", 13, 0, 0, IOS_VFS_OBJECT_DIRECTORY)
        },
        .nested_entries = {
            make_entry("NOTE", 15, TEXT_TYPE, TEXT_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE)
        },
        .entry_count = 4,
        .nested_entry_count = 1
    };
    *device = (struct ios_block_device){ 0 };
    *root = (struct ios_vfs_object){ IOS_VFS_ROOT_OBJECT_ID, IOS_VFS_OBJECT_DIRECTORY, 0 };
    *mount = (struct ios_vfs_mount){
        .driver_name = "fake-vfs",
        .driver_context = directory,
        .device = device,
        .root = root,
        .enumerate = enumerate_directory,
        .lookup = lookup_directory,
        .state = IOS_MOUNT_RW
    };
    vfs_mount_registry_initialize(registry);
    IOS_TEST_ASSERT_STATUS(vfs_mount_root(registry, mount, "/"), IOS_OK);
    IOS_TEST_ASSERT_STATUS(ios_type_catalog_initialize(catalog, 0x7777), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_type_catalog_register(catalog, TEXT_TYPE, IOS_ICON_TEXT, text_capability), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_type_catalog_register(catalog, IMAGE_TYPE, IOS_ICON_IMAGE, image_capability), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_type_catalog_register(
            catalog, UINT64_MAX, IOS_ICON_GENERIC_FILE, &generic_capability
        ), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_service_initialize(
            service, registry, catalog, generic_capability
        ), IOS_OK);

    /* The caller may handle text and images; the other application only images. */
    ios_application_bindings_initialize(&g_bindings);
    IOS_TEST_ASSERT_STATUS(
        ios_application_bindings_register(&g_bindings, CALLER_APPLICATION, TEXT_TYPE), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_application_bindings_register(&g_bindings, CALLER_APPLICATION, IMAGE_TYPE), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_application_bindings_register(&g_bindings, OTHER_APPLICATION, IMAGE_TYPE), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_type_capability_service_initialize(&g_type_capabilities, &g_bindings, catalog),
        IOS_OK);
    initialize_process(&g_process, CALLER_PROCESS, CALLER_APPLICATION);
    initialize_process(&g_other_process, OTHER_PROCESS, OTHER_APPLICATION);
    IOS_TEST_ASSERT_STATUS(
        ios_type_capability_mint(
            &g_type_capabilities, &g_process, *text_capability, &g_text_handle), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_type_capability_mint(
            &g_type_capabilities, &g_process, *image_capability, &g_image_handle), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_service_set_type_authority(
            service, &g_type_capabilities, resolve_process, NULL), IOS_OK);
}

static ios_status dispatch_as(
    struct ios_file_view_service *service,
    ios_u64 process_id,
    ios_u64 application_identity,
    enum ios_shell_operation operation,
    ios_u64 directory_handle,
    ios_u64 type_capability,
    ios_u64 continuation,
    ios_u16 maximum_items,
    struct ios_shell_file_view_reply *reply
)
{
    const struct ios_shell_file_view_request request = {
        .size = sizeof(request),
        .version = IOS_SHELL_PROTOCOL_VERSION,
        .directory_handle = directory_handle,
        .type_icon_capability = type_capability,
        .continuation = continuation,
        .maximum_items = maximum_items
    };
    *reply = (struct ios_shell_file_view_reply){
        .size = sizeof(*reply), .version = IOS_SHELL_PROTOCOL_VERSION
    };
    return ios_file_view_dispatch(
        service, process_id, application_identity, operation, &request, reply
    );
}

static ios_status dispatch(
    struct ios_file_view_service *service,
    enum ios_shell_operation operation,
    ios_u64 type_capability,
    ios_u64 continuation,
    ios_u16 maximum_items,
    struct ios_shell_file_view_reply *reply
)
{
    return dispatch_as(
        service, CALLER_PROCESS, CALLER_APPLICATION, operation,
        IOS_SHELL_ROOT_DIRECTORY_HANDLE, type_capability, continuation, maximum_items, reply
    );
}

static void test_directory_view_returns_bounded_display_safe_entries(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 4 && reply.continuation == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "REPORT") == 0);
    IOS_TEST_ASSERT(reply.entries[0].type_icon_capability == text_capability);
    IOS_TEST_ASSERT(reply.entries[1].type_icon_capability == image_capability);
    IOS_TEST_ASSERT(reply.entries[3].object_kind == IOS_DISPLAY_SAFE_DIRECTORY);
    for (ios_size index = 0; index < reply.item_count; ++index) {
        IOS_TEST_ASSERT(strchr(reply.entries[index].display_name, '.') == NULL);
        IOS_TEST_ASSERT(reply.entries[index].version == IOS_DISPLAY_SAFE_ENTRY_VERSION);
    }
}

static void test_type_and_search_use_binary_hash_then_verify_exact_identity(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_TYPE_VIEW, g_text_handle, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 3);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "REPORT") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[1].display_name, "NOTES") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[2].display_name, "DOCS") == 0);
    IOS_TEST_ASSERT(reply.entries[2].object_kind == IOS_DISPLAY_SAFE_DIRECTORY);

    directory.entries[0].type_prefilter = IMAGE_PREFILTER;
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_TYPE_VIEW, g_text_handle, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 2);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "NOTES") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[1].display_name, "DOCS") == 0);

    directory.entries[0].type_prefilter = TEXT_PREFILTER;
    directory.entries[1].type_prefilter = TEXT_PREFILTER;
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_TYPE_VIEW, g_text_handle, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 3);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "REPORT") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[1].display_name, "NOTES") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[2].display_name, "DOCS") == 0);

    directory.entries[1].type_prefilter = IMAGE_PREFILTER;
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_SEARCH, g_image_handle, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 1);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "CHART") == 0);
}

static void test_pagination_and_forged_type_capability_are_bounded(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_TYPE_VIEW, g_text_handle, 0, 2, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 1 && reply.continuation == 2);
    IOS_TEST_ASSERT_STATUS(
        dispatch(
            &service, IOS_SHELL_TYPE_VIEW, g_text_handle,
            reply.continuation, 2, &reply
        ), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 2 && reply.continuation == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "NOTES") == 0);
    IOS_TEST_ASSERT(strcmp(reply.entries[1].display_name, "DOCS") == 0);
    const ios_size calls_before_forgery = directory.calls;
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_SEARCH, UINT64_C(0xdeadbeef), 0, 4, &reply),
        IOS_ERROR(IOS_E_BAD_HANDLE));
    IOS_TEST_ASSERT(directory.calls == calls_before_forgery);
}

static void test_unmapped_files_receive_nonzero_generic_icon_capability(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    enum ios_presentation_icon icon;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    directory.entries[1].internal_type_identity = UINT64_C(0x5a4950); /* ZIP */
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.entries[1].type_icon_capability != 0);
    IOS_TEST_ASSERT_STATUS(
        ios_type_catalog_resolve_icon(
            &catalog, reply.entries[1].type_icon_capability,
            IOS_TYPE_CATALOG_REGULAR_FILE, &icon
        ), IOS_OK);
    IOS_TEST_ASSERT(icon == IOS_ICON_GENERIC_FILE);
}

static void test_display_path_resolution_uses_exact_three_way_collision_labels(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_vfs_path_context path;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_file_view_resolved_object resolved;
    struct ios_display_safe_entry entries[IOS_FILE_VIEW_DIRECTORY_CAPACITY];
    ios_size entry_count;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(vfs_path_context_initialize(&path, &mount), IOS_OK);
    directory.entries[1] = make_entry(
        "REPORT", 9, IMAGE_TYPE, IMAGE_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE
    );
    directory.entries[2] = make_entry(
        "REPORT", 11, TEXT_TYPE, TEXT_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE
    );
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_list_directory_path(
            &service, &path, "/", entries, IOS_ARRAY_COUNT(entries), &entry_count
        ), IOS_OK);
    IOS_TEST_ASSERT(entry_count == 4);
    IOS_TEST_ASSERT(strcmp(entries[0].display_name, "REPORT") == 0);
    IOS_TEST_ASSERT(strcmp(entries[1].display_name, "REPORT (2)") == 0);
    IOS_TEST_ASSERT(strcmp(entries[2].display_name, "REPORT (3)") == 0);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "REPORT", &resolved), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 7 && resolved.parent_identity == 2);
    IOS_TEST_ASSERT(resolved.internal_type_identity == TEXT_TYPE);
    IOS_TEST_ASSERT(resolved.byte_size == 64);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "report", &resolved), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 7 && resolved.parent_identity == 2);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/REPORT (2)", &resolved
        ), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 9);
    IOS_TEST_ASSERT(resolved.internal_type_identity == IMAGE_TYPE);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/REPORT (3)", &resolved
        ), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 11);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/REPORT.TXT", &resolved
        ), IOS_ERROR(IOS_E_NOT_FOUND));

    directory.entries[0] = make_entry(
        "OTHER", 7, TEXT_TYPE, TEXT_PREFILTER, IOS_VFS_OBJECT_REGULAR_FILE
    );
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "/REPORT", &resolved), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 9);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/REPORT (2)", &resolved
        ), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 11);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/REPORT (3)", &resolved
        ), IOS_ERROR(IOS_E_NOT_FOUND));
}

static void test_directory_listing_keeps_vfs_path_operands(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_vfs_path_context path;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_display_safe_entry entries[IOS_FILE_VIEW_DIRECTORY_CAPACITY];
    ios_size entry_count;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(vfs_path_context_initialize(&path, &mount), IOS_OK);
    memcpy(path.current_directory, "/DOCS.ARC", sizeof("/DOCS.ARC"));
    path.current_directory_identity = 13;
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_list_directory_path(
            &service, &path, ".", entries, IOS_ARRAY_COUNT(entries), &entry_count
        ), IOS_OK
    );
    IOS_TEST_ASSERT(entry_count == 1);
    IOS_TEST_ASSERT(strcmp(entries[0].display_name, "NOTE") == 0);
}

static void test_display_path_resolution_walks_intermediate_directories_and_relative_paths(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_vfs_path_context path;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_file_view_resolved_object resolved;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(vfs_path_context_initialize(&path, &mount), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(
            &service, &path, "/docs/note", &resolved
        ), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 15 && resolved.parent_identity == 13);
    memcpy(path.current_directory, "/DOCS", sizeof("/DOCS"));
    path.current_directory_identity = 13;
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "note", &resolved), IOS_OK);
    IOS_TEST_ASSERT(resolved.object_identity == 15 && resolved.parent_identity == 13);
}

static void test_display_path_resolution_fails_closed_on_incomplete_or_duplicate_view(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_vfs_path_context path;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_file_view_resolved_object resolved;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(vfs_path_context_initialize(&path, &mount), IOS_OK);
    directory.force_truncated = true;
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "REPORT", &resolved),
        IOS_ERROR(IOS_E_NO_SPACE));
    directory.force_truncated = false;
    directory.entries[1].object_identity = directory.entries[0].object_identity;
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_resolve_display_path(&service, &path, "REPORT", &resolved),
        IOS_ERROR(IOS_E_CORRUPT));
}

static void test_replies_carry_process_scoped_tokens_not_object_identities(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    ios_u64 tokens[4];
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 4);
    for (ios_size index = 0; index < reply.item_count; ++index) {
        tokens[index] = reply.entries[index].object_handle;
        IOS_TEST_ASSERT(tokens[index] != 0);
        IOS_TEST_ASSERT(tokens[index] != directory.entries[index].object_identity);
        for (ios_size other = 0; other < index; ++other) {
            IOS_TEST_ASSERT(tokens[other] != tokens[index]);
        }
    }

    /* Re-listing returns the same tokens, so held handles stay usable. */
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
    for (ios_size index = 0; index < reply.item_count; ++index) {
        IOS_TEST_ASSERT(reply.entries[index].object_handle == tokens[index]);
    }

    /* The issued directory token navigates; the raw identity does not. */
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, CALLER_PROCESS, CALLER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            tokens[3], 0, 0, 4, &reply
        ), IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 1);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "NOTE") == 0);
    const ios_size calls_before_forgery = directory.calls;
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, CALLER_PROCESS, CALLER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            13, 0, 0, 4, &reply
        ), IOS_ERROR(IOS_E_BAD_HANDLE));

    /* Another process cannot use the caller's token. */
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, OTHER_PROCESS, OTHER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            tokens[3], 0, 0, 4, &reply
        ), IOS_ERROR(IOS_E_BAD_HANDLE));

    /* A file token is not a directory. */
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, CALLER_PROCESS, CALLER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            tokens[0], 0, 0, 4, &reply
        ), IOS_ERROR(IOS_E_INVALID_ARGUMENT));
    IOS_TEST_ASSERT(directory.calls == calls_before_forgery);

    /* Tokens die with the mount generation. */
    ++mount.generation;
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, CALLER_PROCESS, CALLER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            tokens[3], 0, 0, 4, &reply
        ), IOS_ERROR(IOS_E_BAD_HANDLE));
}

static void test_object_token_slots_are_recycled_with_new_generations(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    ios_u64 first_directory_token;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
    first_directory_token = reply.entries[3].object_handle;
    /* Issue enough distinct objects to recycle every slot at least once. */
    for (ios_u64 round = 0; round < IOS_FILE_VIEW_OBJECT_TOKEN_CAPACITY; ++round) {
        for (ios_size index = 0; index < 3; ++index) {
            directory.entries[index].object_identity = 1000U + round * 3U + index;
        }
        IOS_TEST_ASSERT_STATUS(
            dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 3, &reply), IOS_OK);
    }
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, CALLER_PROCESS, CALLER_APPLICATION, IOS_SHELL_DIRECTORY_VIEW,
            first_directory_token, 0, 0, 4, &reply
        ), IOS_ERROR(IOS_E_BAD_HANDLE));
}

static void test_type_view_requires_a_binding_authorized_process_capability(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    ios_handle other_text_handle = IOS_INVALID_HANDLE;
    ios_handle other_image_handle = IOS_INVALID_HANDLE;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    const ios_size calls_before = directory.calls;

    /* A raw catalog value, as handed out for icons, is not authority. */
    IOS_TEST_ASSERT(
        IOS_FAILED(dispatch(&service, IOS_SHELL_TYPE_VIEW, text_capability, 0, 4, &reply)));
    IOS_TEST_ASSERT(
        IOS_FAILED(dispatch(&service, IOS_SHELL_SEARCH, image_capability, 0, 4, &reply)));

    /* An application without a text binding cannot obtain or borrow one. */
    IOS_TEST_ASSERT_STATUS(
        ios_type_capability_mint(
            &g_type_capabilities, &g_other_process, text_capability, &other_text_handle),
        IOS_ERROR(IOS_E_ACCESS_DENIED));
    IOS_TEST_ASSERT(
        IOS_FAILED(dispatch_as(
            &service, OTHER_PROCESS, OTHER_APPLICATION, IOS_SHELL_TYPE_VIEW,
            IOS_SHELL_ROOT_DIRECTORY_HANDLE, g_text_handle, 0, 4, &reply)));
    IOS_TEST_ASSERT(directory.calls == calls_before);

    /* Its own bound type works, and replies carry only the presentation capability. */
    IOS_TEST_ASSERT_STATUS(
        ios_type_capability_mint(
            &g_type_capabilities, &g_other_process, image_capability, &other_image_handle),
        IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        dispatch_as(
            &service, OTHER_PROCESS, OTHER_APPLICATION, IOS_SHELL_SEARCH,
            IOS_SHELL_ROOT_DIRECTORY_HANDLE, other_image_handle, 0, 4, &reply),
        IOS_OK);
    IOS_TEST_ASSERT(reply.item_count == 1);
    IOS_TEST_ASSERT(strcmp(reply.entries[0].display_name, "CHART") == 0);
    IOS_TEST_ASSERT(reply.entries[0].type_icon_capability == image_capability);
    IOS_TEST_ASSERT(reply.entries[0].object_handle != other_image_handle);
}

static void test_type_view_fails_closed_without_type_authority(void)
{
    struct fake_directory directory;
    struct ios_block_device device;
    struct ios_vfs_object root;
    struct ios_vfs_mount mount;
    struct ios_vfs_mount_registry registry;
    struct ios_type_catalog catalog;
    struct ios_file_view_service service;
    struct ios_shell_file_view_reply reply;
    ios_type_icon_capability text_capability;
    ios_type_icon_capability image_capability;
    ios_type_icon_capability generic_capability;
    initialize_stack(
        &directory, &device, &root, &mount, &registry, &catalog, &service,
        &text_capability, &image_capability
    );
    IOS_TEST_ASSERT_STATUS(
        ios_type_catalog_find_capability(&catalog, UINT64_MAX, &generic_capability), IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        ios_file_view_service_initialize(&service, &registry, &catalog, generic_capability),
        IOS_OK);
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_TYPE_VIEW, g_text_handle, 0, 4, &reply),
        IOS_ERROR(IOS_E_ACCESS_DENIED));
    IOS_TEST_ASSERT_STATUS(
        dispatch(&service, IOS_SHELL_DIRECTORY_VIEW, 0, 0, 4, &reply), IOS_OK);
}

const struct ios_test_case ios_test_cases[] = {
    IOS_TEST_CASE(test_directory_view_returns_bounded_display_safe_entries),
    IOS_TEST_CASE(test_type_and_search_use_binary_hash_then_verify_exact_identity),
    IOS_TEST_CASE(test_pagination_and_forged_type_capability_are_bounded),
    IOS_TEST_CASE(test_unmapped_files_receive_nonzero_generic_icon_capability),
    IOS_TEST_CASE(test_display_path_resolution_uses_exact_three_way_collision_labels),
    IOS_TEST_CASE(test_directory_listing_keeps_vfs_path_operands),
    IOS_TEST_CASE(test_display_path_resolution_walks_intermediate_directories_and_relative_paths),
    IOS_TEST_CASE(test_display_path_resolution_fails_closed_on_incomplete_or_duplicate_view),
    IOS_TEST_CASE(test_replies_carry_process_scoped_tokens_not_object_identities),
    IOS_TEST_CASE(test_object_token_slots_are_recycled_with_new_generations),
    IOS_TEST_CASE(test_type_view_requires_a_binding_authorized_process_capability),
    IOS_TEST_CASE(test_type_view_fails_closed_without_type_authority)
};

const size_t ios_test_case_count = IOS_ARRAY_COUNT(ios_test_cases);
