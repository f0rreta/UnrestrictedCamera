#pragma once

// vise-menu.asi extension table, copied from VISE sdk/examples/custom_menu_plugin.cpp
// (MIT, see THIRD_PARTY_LICENSES.txt). Fields are only ever appended.

#include <vise.h>

#include <cstddef>
#include <cstdint>

extern "C" {

typedef uint64_t vise_menu_ext_handle_t;

typedef void (VISE_CALL *vise_menu_action_fn)(void* user);
typedef void (VISE_CALL *vise_menu_toggle_fn)(void* user, int32_t enabled);
typedef void (VISE_CALL *vise_menu_int_fn)(void* user, int32_t value);
typedef void (VISE_CALL *vise_menu_float_fn)(void* user, float value);

typedef struct vise_menu_ext_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    vise_status_t (VISE_CALL *register_submenu)(
        const char* page_id,
        const char* title,
        const char* description,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_submenu)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *register_action)(
        const char* page_id,
        const char* label,
        const char* description,
        vise_menu_action_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_toggle)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        vise_menu_toggle_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_item)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *set_toggle_state)(
        vise_menu_ext_handle_t handle,
        int32_t enabled);

    /* Appended in ABI 1.1: 1 while the vise-menu overlay is open, 0 otherwise.
     * Safe from any thread. Check vise_menu_ext_has_is_menu_open() first. */
    int32_t (VISE_CALL *is_menu_open)(void);

    /* Appended in ABI 1.2: number, list and heading rows. */
    vise_status_t (VISE_CALL *register_int)(
        const char* page_id, const char* label, const char* description,
        int32_t initial_value, int32_t min_value, int32_t max_value, int32_t step,
        vise_menu_int_fn fn, void* user, vise_menu_ext_handle_t* out_handle);
    vise_status_t (VISE_CALL *register_float)(
        const char* page_id, const char* label, const char* description,
        float initial_value, float min_value, float max_value, float step,
        vise_menu_float_fn fn, void* user, vise_menu_ext_handle_t* out_handle);
    vise_status_t (VISE_CALL *register_list)(
        const char* page_id, const char* label, const char* description,
        const char* const* options, uint32_t option_count, int32_t initial_index,
        vise_menu_int_fn fn, void* user, vise_menu_ext_handle_t* out_handle);
    vise_status_t (VISE_CALL *register_header)(
        const char* page_id, const char* label, vise_menu_ext_handle_t* out_handle);
    vise_status_t (VISE_CALL *set_int)(vise_menu_ext_handle_t handle, int32_t value);
    vise_status_t (VISE_CALL *set_float)(vise_menu_ext_handle_t handle, float value);
    vise_status_t (VISE_CALL *set_list_index)(vise_menu_ext_handle_t handle, int32_t index);

    /* Appended after set_list_index, same ABI 1.2. */
    vise_status_t (VISE_CALL *register_info)(
        const char* page_id, const char* label, const char* text, vise_menu_ext_handle_t* out_handle);
    vise_status_t (VISE_CALL *set_info_text)(vise_menu_ext_handle_t handle, const char* text);
    vise_status_t (VISE_CALL *set_label)(vise_menu_ext_handle_t handle, const char* label);
    vise_status_t (VISE_CALL *set_description)(vise_menu_ext_handle_t handle, const char* description);
    vise_status_t (VISE_CALL *set_visible)(vise_menu_ext_handle_t handle, int32_t visible);
} vise_menu_ext_v1;

typedef const vise_menu_ext_v1* (VISE_CALL *vise_menu_get_ext_v1_fn)(void);

}

// Actions and submenus exist since the first version; info rows are optional.
inline bool menu_ext_usable(const vise_menu_ext_v1* ext) noexcept {
    return ext && ext->size >= offsetof(vise_menu_ext_v1, is_menu_open) && ext->abi_major == 1 && ext->register_submenu &&
           ext->unregister_submenu && ext->register_action;
}

inline bool menu_ext_has_info(const vise_menu_ext_v1* ext) noexcept {
    return ext->size >= offsetof(vise_menu_ext_v1, set_info_text) + sizeof(ext->set_info_text) && ext->register_info &&
           ext->set_info_text;
}
