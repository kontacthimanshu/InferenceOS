#ifndef INFERENCEOS_FILE_VIEW_H
#define INFERENCEOS_FILE_VIEW_H

#include <inferenceos/shell_protocol.h>
#include <inferenceos/type_capability.h>
#include <inferenceos/type_catalog.h>
#include <inferenceos/vfs.h>

enum {
    IOS_FILE_VIEW_DIRECTORY_CAPACITY = 64,
    IOS_FILE_VIEW_OBJECT_TOKEN_CAPACITY = 256
};

/*
 * Application-facing replies never carry VFS object identities, which encode
 * on-disk cluster and slot locations. Each entry instead carries a token that
 * is valid only for the process and application it was issued to, only for
 * the current mount generation, and only until its slot is recycled.
 */
struct ios_file_view_object_token {
    ios_u64 owner_process_id;
    ios_u64 owner_application_identity;
    ios_u64 object_identity;
    ios_u32 mount_generation;
    ios_u32 generation;
    enum ios_vfs_object_kind kind;
    bool occupied;
};

typedef ios_status (*ios_file_view_process_resolver)(
    void *context,
    ios_u64 process_id,
    ios_u64 application_identity,
    const struct ios_process **process
);

struct ios_file_view_service {
    struct ios_vfs_mount_registry *mount_registry;
    const struct ios_type_catalog *type_catalog;
    ios_type_icon_capability generic_file_capability;
    const struct ios_type_capability_service *type_capabilities;
    ios_file_view_process_resolver resolve_process;
    void *resolve_process_context;
    struct ios_file_view_object_token tokens[IOS_FILE_VIEW_OBJECT_TOKEN_CAPACITY];
    ios_u32 next_token_generation;
    ios_size next_token_eviction;
    struct ios_vfs_directory_entry candidates[IOS_FILE_VIEW_DIRECTORY_CAPACITY];
    struct ios_display_safe_entry display_entries[IOS_FILE_VIEW_DIRECTORY_CAPACITY];
    ios_size disambiguation_workspace[IOS_FILE_VIEW_DIRECTORY_CAPACITY];
};

struct ios_file_view_resolved_object {
    struct ios_vfs_mount *mount;
    ios_u64 object_identity;
    ios_u64 parent_identity;
    ios_u64 internal_type_identity;
    ios_u64 byte_size;
    ios_u64 allowed_operations;
    ios_u32 generic_attributes;
    enum ios_vfs_object_kind kind;
};

ios_status ios_file_view_service_initialize(
    struct ios_file_view_service *service,
    struct ios_vfs_mount_registry *mount_registry,
    const struct ios_type_catalog *type_catalog,
    ios_type_icon_capability generic_file_capability
);

/*
 * TYPE_VIEW and SEARCH fail closed with IOS_E_ACCESS_DENIED until this is
 * configured: they require a process type-capability handle minted against
 * the trusted application binding registry.
 */
ios_status ios_file_view_service_set_type_authority(
    struct ios_file_view_service *service,
    const struct ios_type_capability_service *type_capabilities,
    ios_file_view_process_resolver resolve_process,
    void *resolve_process_context
);

ios_status ios_file_view_dispatch(
    void *context,
    ios_u64 caller_process_id,
    ios_u64 caller_application_identity,
    enum ios_shell_operation operation,
    const struct ios_shell_file_view_request *request,
    struct ios_shell_file_view_reply *reply
);

ios_status ios_file_view_list_directory_path(
    struct ios_file_view_service *service,
    const struct ios_vfs_path_context *path_context,
    const char *path,
    struct ios_display_safe_entry *entries,
    ios_size capacity,
    ios_size *entry_count
);

ios_status ios_file_view_resolve_display_path(
    struct ios_file_view_service *service,
    const struct ios_vfs_path_context *path_context,
    const char *path,
    struct ios_file_view_resolved_object *resolved
);

#endif
