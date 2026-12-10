/* Programme de test Windows (graphique) : affiche une boîte de message. */
#include <windows.h>

void __stdcall start(void) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char msg[160] = "Ce .exe Windows affiche une bo\xeete de dialogue\nsur PrismeOS. Il est ";
    char *p = msg + lstrlenA(msg);
    p[0] = '0' + t.wHour / 10; p[1] = '0' + t.wHour % 10; p[2] = 'h';
    p[3] = '0' + t.wMinute / 10; p[4] = '0' + t.wMinute % 10; p[5] = '.'; p[6] = 0;
    MessageBoxA(0, msg, "Bonjour depuis un .exe", MB_OK | MB_ICONINFORMATION);
    ExitProcess(0);
}
