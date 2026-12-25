// The dialogs of the module `ui`
#ifndef LUNETTE_DIALOG_H
#define LUNETTE_DIALOG_H

#include "kernel/module.h"

typedef struct HWND__ *HWND;

// The arguments are a record and a window, which module `ui` turns into its handle. nullptr: none
CallStatus dialog_ask(Call *call, HWND owner);
CallStatus dialog_open(Call *call, HWND owner);
CallStatus dialog_save(Call *call, HWND owner);
CallStatus dialog_folder(Call *call, HWND owner);

// Fields of the records, for the descriptions
extern const char DIALOG_QUESTION[], DIALOG_FILE_TYPE[], DIALOG_FILE[];

#endif
