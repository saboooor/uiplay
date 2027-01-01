#ifndef UIPLAY_H
#define UIPLAY_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Thread-safe opaque handle. Finish all calls before freeing it once. */
typedef struct UiPlayReceiver UiPlayReceiver;
UiPlayReceiver *uiplay_receiver_new(void);
void uiplay_receiver_free(UiPlayReceiver *receiver);

/* All returned strings are owned UTF-8. Free each once, including errors. */
void uiplay_string_free(char *value);

/* These synchronous operations return NULL on success, an error otherwise. */
/* Pass NULL for device_id on first use. Persist the ID from the snapshot. */
char *uiplay_start(const UiPlayReceiver *receiver, const char *name, const char *device_id);
char *uiplay_stop(const UiPlayReceiver *receiver);
enum UiPlayCommand { UIPLAY_PREVIOUS = 0, UIPLAY_TOGGLE = 1, UIPLAY_NEXT = 2 };
char *uiplay_control(const UiPlayReceiver *receiver, uint32_t command);

/* JSON Snapshot, or NULL on failure. */
char *uiplay_snapshot(const UiPlayReceiver *receiver);

/* Nonblocking. Writes up to 4096 whole S16LE stereo frames at 44100 Hz.
   Supply an initialized buffer. Capacity and return value are in bytes. */
size_t uiplay_read_pcm(const UiPlayReceiver *receiver, uint8_t *out, size_t capacity);

/* Returns the required bytes, or 0 if absent/stale. Writes only when the
   full image fits. Pass NULL to query size before allocating a buffer. */
size_t uiplay_artwork(const UiPlayReceiver *receiver, uint64_t revision, uint8_t *out, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
