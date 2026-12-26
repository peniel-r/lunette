// What pipes, serial ports and HID devices have in common: a handle of Windows from which one task reads while another
// one writes. Closing it ends both.
#ifndef LUNETTE_CHANNEL_H
#define LUNETTE_CHANNEL_H

#include "kernel/job.h"

#include <windows.h>

extern const ObjectType SERIAL_TYPE; // In serial.c

// Jobs may still use it when the script has closed it, so the last one frees it. Only `gone` is for them all: it is set
// when it is closed
typedef struct {
    App          *app;
    const char   *noun; // For errors: "pipe"
    volatile LONG users;
    HANDLE        handle, gone;
    bool          is_reading, is_writing; // Only for the main thread
    char         *data;                   // What was read, but not given out yet. Only for the job that reads
    size_t        start, end, cap;
    uint32_t      input, output, feature; // Of a HID device: how long its reports are
} Channel;

// The first member of a struct of the module
typedef struct {
    Job          job;
    Channel     *channel;
    const Grant *grant; // For opening
    Text         text;  // The name, or what to write
    size_t       count; // How much to read at most
    double       timeout;
    OVERLAPPED   overlapped;
} ChannelJob;

[[nodiscard]] Channel *channel_create(App *app, const char *noun); // Without a handle. nullptr without memory
void                   channel_destroy(void *channel);             // Of its ObjectType

// ---- Functions of a module

// A job whose `work` opens job->channel. Its text is the first argument
[[nodiscard]] ChannelJob *channel_open(Call *call, size_t size, const char *noun, const char *capability,
                                       void (*work)(Job *));
CallStatus                channel_opened(Job *job, Call *call, const ObjectType *type); // For its `finish`

typedef enum { CHANNEL_USES, CHANNEL_READS, CHANNEL_WRITES } ChannelUse;
// Runs `work` with the object that is the first argument. `timeout` is the number of an optional argument, or 0
CallStatus channel_start(Call *call, ChannelUse use, int timeout, void (*work)(Job *), Text text, size_t count);

CallStatus channel_write(Call *call);     // self, text, timeout?
CallStatus channel_read_line(Call *call); // self, timeout?
CallStatus channel_read(Call *call);      // self, count?, timeout?

// ---- For `work`

// Ends what `started` began, or cancels it at `deadline`. Afterwards Windows no longer uses the memory
bool     channel_complete(ChannelJob *job, BOOL started, uint64_t deadline, DWORD *done);
bool     channel_has_event(ChannelJob *job); // Before the first use of job->overlapped
uint64_t channel_deadline(const ChannelJob *job);

#endif
