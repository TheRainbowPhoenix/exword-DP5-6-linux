// Adapted from Exword-toybox src/keymap.c, takeover 5b6576c7284e00f6d9f58caa72a88f69f2766777.
int shell_touch_symbol(unsigned page, unsigned row, unsigned col)
{
    static const char *const pages[2][3]={
        { "1234567890", ".,/-\\:;?=+", "!@#$%^&*()" },
        { "1234567890", "[]{}<>|'\"\x60", "_%~!@#$^&*" }
    };
    if(page>=2 || row>=3 || col>=10) return 0;
    return pages[page][row][col];
}
