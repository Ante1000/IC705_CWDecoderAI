// Prosigns: signs sent without letter gaps. Each is one character between the decoder and the window, one that no
// Morse letter gives; it is written as two letters, yellow in the window and <SK> in the file on the card.
#ifndef PROSIGN_H
#define PROSIGN_H
enum { BITS_BK = 197 };                     // -...-.- , the only one with seven marks; the others are in the Morse tables
#define PROSIGN_TABLE [42] = '+', [54] = '$', [69] = '>', [40] = '&', [34] = '!', [53] = '<'
static inline const char *prosign(char c) {
    switch (c) {
    case '+': return "AR";
    case '$': return "KN";
    case '>': return "SK";
    case '&': return "AS";
    case '!': return "SN";
    case '<': return "KA";
    case '#': return "BK";
    }
    return 0;
}
#endif
