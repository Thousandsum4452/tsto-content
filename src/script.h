#pragma once
// The downloader script the user brings (downloadDlcs.py): where to download from, and what.
//
// The app has no address of its own. It reads the settings at the top of the script, so when somebody changes the script
// the user only copies the new one over the old. Nothing in it is run. Understood are lines like
//     BASE_URL = "http://host/path/"       LANGUAGE = ["all", "en"]       ALL_TIERS = True
// over several lines too, with comments, and texts put together with + from others. The rest of the script is passed over.
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char file[64];               // the script's name
    char host[128];
    int port;
    char base[200];              // begins and ends with '/'; the indexes are under it as dlc/DLCIndex...zip
    char languages[200];         // ",all,en," ; "" when the script doesn't say
    char tiers[200];             // the same for the sizes
    bool all_languages, all_tiers;
} Script;

// Looks for the script in the data folder (any .py there; the newest that has an address). false: why says what is wrong.
bool script_find(const char *data, Script *s, char *why, size_t n);
bool script_read(const char *text, Script *s, char *why, size_t n);          // the text of one
bool script_lists(const char *list, const char *word);                       // is it in languages or tiers?
