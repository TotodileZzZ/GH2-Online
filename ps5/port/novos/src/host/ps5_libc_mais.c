/* GNU's, which no system library is sure to export. Built with -fno-builtin,
 * or the compiler would turn each into a call to itself. */
#include <math.h>
void sincos(double x, double *s, double *c) { *s = sin(x); *c = cos(x); }
void sincosf(float x, float *s, float *c) { *s = sinf(x); *c = cosf(x); }
