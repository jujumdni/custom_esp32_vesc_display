#include "app/storage_assets.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "FS.h"
#include "SD_MMC.h"

namespace app {
namespace {

static void *sd_fs_open(lv_fs_drv_t *drv, const char *path, lv_fs_mode_t mode) {
    (void)drv;
    File *f = new File();
    String p = "/";
    p += path;
    const char *m = (mode == LV_FS_MODE_WR) ? "w" : "r";
    *f = SD_MMC.open(p.c_str(), m);
    if (!(*f)) {
        delete f;
        return nullptr;
    }
    return static_cast<void *>(f);
}

static lv_fs_res_t sd_fs_close(lv_fs_drv_t *drv, void *file_p) {
    (void)drv;
    File *f = static_cast<File *>(file_p);
    f->close();
    delete f;
    return LV_FS_RES_OK;
}

static lv_fs_res_t sd_fs_read(lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br) {
    (void)drv;
    File *f = static_cast<File *>(file_p);
    *br = f->read(static_cast<uint8_t *>(buf), btr);
    return LV_FS_RES_OK;
}

static lv_fs_res_t sd_fs_seek(lv_fs_drv_t *drv, void *file_p, uint32_t pos, lv_fs_whence_t whence) {
    (void)drv;
    File *f = static_cast<File *>(file_p);
    SeekMode mode = SeekSet;
    if (whence == LV_FS_SEEK_CUR) {
        mode = SeekCur;
    }
    if (whence == LV_FS_SEEK_END) {
        mode = SeekEnd;
    }
    f->seek(pos, mode);
    return LV_FS_RES_OK;
}

static lv_fs_res_t sd_fs_tell(lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p) {
    (void)drv;
    File *f = static_cast<File *>(file_p);
    *pos_p = f->position();
    return LV_FS_RES_OK;
}

}  // namespace

lv_img_dsc_t *preload_image_to_psram(const char *path) {
    File f = SD_MMC.open(path, "r");
    if (!f) {
        return nullptr;
    }

    size_t size = f.size();
    if (size <= 4) {
        f.close();
        return nullptr;
    }

    lv_img_dsc_t *dsc = static_cast<lv_img_dsc_t *>(heap_caps_malloc(sizeof(lv_img_dsc_t), MALLOC_CAP_SPIRAM));
    if (!dsc) {
        f.close();
        return nullptr;
    }

    f.read(reinterpret_cast<uint8_t *>(&dsc->header), 4);
    dsc->data_size = size - 4;

    uint8_t *buffer = static_cast<uint8_t *>(heap_caps_malloc(dsc->data_size, MALLOC_CAP_SPIRAM));
    if (!buffer) {
        f.close();
        heap_caps_free(dsc);
        return nullptr;
    }

    f.read(buffer, dsc->data_size);
    f.close();

#if LV_COLOR_16_SWAP
    if (dsc->header.cf == LV_IMG_CF_TRUE_COLOR || dsc->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA) {
        uint8_t bpp = (dsc->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA) ? 3 : 2;
        for (size_t i = 0; i < dsc->data_size; i += bpp) {
            if (i + 1 < dsc->data_size) {
                uint8_t temp = buffer[i];
                buffer[i] = buffer[i + 1];
                buffer[i + 1] = temp;
            }
        }
    }
#endif

    dsc->data = buffer;
    return dsc;
}

void init_sd_fs() {
    static lv_fs_drv_t drv;
    lv_fs_drv_init(&drv);
    drv.letter = 'A';
    drv.cache_size = 4096;
    drv.open_cb = sd_fs_open;
    drv.close_cb = sd_fs_close;
    drv.read_cb = sd_fs_read;
    drv.seek_cb = sd_fs_seek;
    drv.tell_cb = sd_fs_tell;
    lv_fs_drv_register(&drv);
}

}  // namespace app
