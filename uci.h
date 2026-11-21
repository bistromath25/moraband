/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

#ifndef UCI_H
#define UCI_H

#define ENGINE_NAME "Moraband"
#define ENGINE_AUTHOR "Brighten Zhang"
#define ENGINE_VERSION "1.4.0"

extern int HASH_SIZE;
extern int NUM_THREADS;
extern int MOVE_OVERHEAD;
extern bool IS_UCI_CHESS960;

void uci();

#endif
