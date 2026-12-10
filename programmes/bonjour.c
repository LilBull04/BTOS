/* Programme de test Windows (console). Compilé avec le compilateur Windows standard
 * (MinGW, i686) : c'est un vrai .exe, qui tourne aussi sous Windows.
 * Encodage des chaînes : Windows-1252 (accents en \xNN). */
#include <windows.h>

static void say(HANDLE out, const char *s) {
    DWORD n;
    WriteConsoleA(out, s, lstrlenA(s), &n, 0);
}

void __stdcall start(void) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    char name[64];
    DWORD n = 0;

    SetConsoleTextAttribute(out, 14);
    say(out, "Bonjour ! Je suis un vrai programme Windows (.exe).\n");
    SetConsoleTextAttribute(out, 7);
    say(out, "Je tourne pourtant sur PrismeOS, sans Windows.\n\n");
    say(out, "Comment t'appelles-tu ? ");
    ReadConsoleA(in, name, sizeof name - 1, &n, 0);
    while (n && (name[n - 1] == '\n' || name[n - 1] == '\r')) n--;
    name[n] = 0;

    SetConsoleTextAttribute(out, 10);
    say(out, "Enchant\xe9, ");
    say(out, n ? name : "inconnu");
    say(out, " !\n");
    SetConsoleTextAttribute(out, 7);

    say(out, "Compte \xe0 rebours : ");
    for (int i = 3; i > 0; i--) {
        char c[3] = { '0' + i, ' ', 0 };
        say(out, c);
        Sleep(400);
    }
    say(out, "partez !\n");
    ExitProcess(0);
}
