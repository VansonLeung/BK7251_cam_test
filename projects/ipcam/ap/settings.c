#include <string.h>
#include <os/os.h>
#include <components/system.h>
#include <bk_ef.h>
#include "ipcam.h"

static ipcam_config_t current = {0, 10, 15, 0x84, 0x03};
static bool reboot_pending, reboot_started, storage_ready;
static beken_mutex_t settings_lock;

const ipcam_config_t *ipcam_config(void) { return &current; }
const char *ipcam_codec_name(void) { return current.codec ? "h264" : "mjpeg"; }

int ipcam_config_load(void)
{
    int rc = rtos_init_mutex(&settings_lock);
    if (rc != BK_OK || easyflash_init() != EF_NO_ERR) return BK_FAIL;
    storage_ready = true;
    ipcam_config_t saved;
    if (bk_get_env_enhance("ipcam.v2", &saved, sizeof(saved)) == sizeof(saved) &&
        ipcam_config_validate(&saved) == BK_OK) current = saved;
    return BK_OK;
}

int ipcam_config_save(const ipcam_config_t *c)
{
    if (!storage_ready || !settings_lock || ipcam_config_validate(c) != BK_OK) return BK_FAIL;
    /* Current capture configuration stays immutable until reboot. */
    rtos_lock_mutex(&settings_lock);
    int rc = reboot_pending ? BK_FAIL : bk_set_env_enhance("ipcam.v2", c, sizeof(*c));
    if (rc == EF_NO_ERR) reboot_pending = true;
    rtos_unlock_mutex(&settings_lock);
    return rc == EF_NO_ERR ? BK_OK : BK_FAIL;
}

static void reboot_task(void *arg)
{
    (void)arg;
    rtos_delay_milliseconds(1200); /* Allow the HTTP response to leave first. */
    bk_reboot();
    rtos_delete_thread(NULL);
}

int ipcam_schedule_reboot(void)
{
    rtos_lock_mutex(&settings_lock);
    if (!reboot_pending || reboot_started) { rtos_unlock_mutex(&settings_lock); return BK_FAIL; }
    reboot_started = true;
    beken_thread_t thread = NULL;
    int rc = rtos_create_thread(&thread, 5, "settings_reboot", reboot_task, 2048, NULL);
    if (rc != BK_OK) reboot_pending = reboot_started = false;
    rtos_unlock_mutex(&settings_lock);
    return rc;
}
