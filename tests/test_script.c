// Reading the user's script (script.c). With arguments: those files are read, and what is found is printed.
#include "../src/script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static Script x;
static char why[200];
static bool rd(const char *text) { why[0] = 0; return script_read(text, &x, why, sizeof why); }
static bool at(const char *host, int port, const char *base) { return !strcmp(x.host, host) && x.port == port && !strcmp(x.base, base); }

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        static char text[1 << 20];
        FILE *f = fopen(argv[i], "rb");
        text[f ? fread(text, 1, sizeof text - 1, f) : 0] = 0;
        if (f) fclose(f);
        if (rd(text)) printf("%s: %s:%d%s languages %s%s sizes %s%s\n", argv[i], x.host, x.port, x.base, x.languages, x.all_languages ? " (all)" : "", x.tiers, x.all_tiers ? " (all)" : "");
        else printf("%s: no: %s\n", argv[i], why);
    }
    if (argc > 1) return 0;
    CHECK(rd("BASE_URL = \"http://a.example/x/simpsons/\"") && at("a.example", 80, "/x/simpsons/") && !x.languages[0] && !x.all_tiers);
    CHECK(rd("URL_DLC_BASE  = 'http://a.example:8080/x'\r\nlang = [ 'all', 'en' ] # en,fr\r\ntier = [ 'all', '100' ]\r\n") && at("a.example", 8080, "/x/"));
    CHECK(!strcmp(x.languages, ",all,en,") && !strcmp(x.tiers, ",all,100,"));
    CHECK(rd("HOST = 'a.example'\nBASE_URL: str = f\"http://{HOST}/s/\"  # there") && at("a.example", 80, "/s/"));
    CHECK(rd("HOST = \"http://a.example\"\nBASE = HOST + '/net' \\\n   + \"/s/\"\n") && at("a.example", 80, "/net/s/"));
    CHECK(rd("BASE_URL = (\n  'http://a.example/' # one\n  'simpsons/'\n)\nTIER = ('25', 'iphone',)\nLANGUAGES = {'en'}\nALL_LANGS=True\n") && at("a.example", 80, "/simpsons/"));
    CHECK(!strcmp(x.tiers, ",25,iphone,") && !strcmp(x.languages, ",en,") && x.all_languages);
    CHECK(rd("DOCS = 'http://help.example/'\nBASE_URL = 'http://a.example/s/'\nPROJECT = 'http://git.example/'") && at("a.example", 80, "/s/"));
    CHECK(rd("INDEX = 'http://a.example/q/dlc/DLCIndex.zip'\n") && at("a.example", 80, "/q/"));
    CHECK(rd("LANGUAGE = ['all'] + ['de']\nX = 'http://a.example'\n") && !strcmp(x.languages, ",all,de,") && at("a.example", 80, "/"));
    CHECK(rd("\xef\xbb\xbf" "BASE_URL='http://a.example/s/'"));
    CHECK(rd("BASE_URL = 'http://old.example/s/'\nBASE_URL = 'http://new.example/s/'\n") && at("new.example", 80, "/s/"));
    CHECK(rd("Q = \"\"\"some\nBASE_URL here\n\"\"\"\nN = [1, 2.5, None]\nZ = f(3)\nBASE_URL = 'http://a.example/s/'\ndef f(a):\n    BASE_URL = 'http://no.example/'\n") && at("a.example", 80, "/s/"));
    CHECK(!rd("BASE_URL = 'https://a.example/s/'") && strstr(why, "https"));
    CHECK(!rd("print('hello')\n") && strstr(why, "no address"));
    CHECK(!rd("") && !rd("BASE_URL = \"http://a.exam") && !rd("BASE_URL = [") && !rd("BASE_URL = 'http://'") && !rd("BASE_URL = 'http://a b/'") && !rd("BASE_URL='http://a.example:99999/'"));
    CHECK(!rd("BASE_URL = 'http://a.example/\\r\\nX: 1/'") && !rd("BASE_URL = 'http://u:p@a.example/'"));
    char *deep = malloc(4000);
    memset(deep, '[', 3999); deep[3999] = 0; memcpy(deep, "A=", 2);
    CHECK(!rd(deep));
    free(deep);
    srand(5);
    for (int i = 0; i < 200000; i++) {                // rubbish must not hurt
        static const char *const bits[] = { "A", "=", "'", "\"", "[", "]", "(", ")", "+", "\n", " ", "http://a/", "\\", "f'", "{A}", "#", ",", "True", "\"\"\"", "BASE_URL" };
        char t[200] = "";
        for (int k = rand() % 24; k > 0; k--) strcat(t, bits[rand() % 20]);
        rd(t);
    }
    printf("script: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail > 0;
}
