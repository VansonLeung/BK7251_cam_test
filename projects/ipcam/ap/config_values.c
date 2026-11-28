#ifdef IPCAM_HOST_TEST
#include "host_shim.h"
#define BK_FAIL -1
#else
#include <os/os.h>
#endif
#include "ipcam.h"

ipcam_config_t ipcam_config_preset(unsigned codec, unsigned fps)
{
    ipcam_config_t c = {codec, fps, fps <= 15 ? 15 : fps == 20 ? 16 : fps == 25 ? 20 : 24,
                        fps <= 15 ? 0x84 : 0x85, fps <= 15 ? 0x03 : 0x87};
    return c;
}

int ipcam_config_validate(const ipcam_config_t *c)
{
    return c && c->codec <= 1 &&
        (c->fps == 10 || c->fps == 15 || c->fps == 20 || c->fps == 25 || c->fps == 30) &&
        (c->mclk == 15 || c->mclk == 16 || c->mclk == 20 || c->mclk == 24) &&
        (c->pll == 0x84 || c->pll == 0x85) && c->sync <= 255 ? BK_OK : BK_FAIL;
}
