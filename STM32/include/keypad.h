#ifndef KEYPAD_H
#define KEYPAD_H

#define KEYPAD_MULTIPLE_KEYS   ((char)0x7f)

void Keypad_Init(void);

char Keypad_Scan(void);

#endif
