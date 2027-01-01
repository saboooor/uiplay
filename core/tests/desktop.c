#include "uiplay.h"

#include <assert.h>
#include <string.h>

int main(void) {
    UiPlayReceiver *receiver = uiplay_receiver_new();
    assert(receiver != NULL);

    char *snapshot = uiplay_snapshot(receiver);
    assert(snapshot && strstr(snapshot, "\"playback\":\"stopped\""));
    uiplay_string_free(snapshot);

    char *error = uiplay_start(receiver, " ", NULL);
    assert(error && *error);
    uiplay_string_free(error);
    error = uiplay_control(receiver, UIPLAY_NEXT);
    assert(error && *error);
    uiplay_string_free(error);

    uint8_t buffer[16] = {0};
    assert(uiplay_read_pcm(receiver, buffer, sizeof buffer) == 0);
    assert(uiplay_artwork(receiver, 0, NULL, 0) == 0);
    assert(uiplay_stop(receiver) == NULL);
    uiplay_receiver_free(receiver);
    uiplay_string_free(NULL);
    uiplay_receiver_free(NULL);
    return 0;
}
