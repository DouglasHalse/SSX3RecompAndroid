/* Best-effort scheduling hints for the threads that carry a frame. */
#ifndef SSX3_THREAD_TUNE_H
#define SSX3_THREAD_TUNE_H

/* Ask for a negative nice on the calling thread (apps usually cannot get one,
 * which is logged once and otherwise ignored); `pin` moves it onto the fastest
 * CPU cluster when RECOMP_TUNE asks for that. Never fatal. */
void ssx3_TuneThread(const char *role, int pin);

#endif
