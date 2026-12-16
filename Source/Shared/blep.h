// Elliptic BLEP, ported from signalsmith-audio: https://github.com/Signalsmith-Audio/elliptic-blep
// An 11th-order 20kHz elliptic lowpass expressed as a sum of 1-pole filters (2 real, 6 complex)

#include <math.h>
#include <stddef.h>
#include <string.h>

#define BLEP_POLES 8
#define BLEP_STEPS 127  // fractional-sample resolution of the pole lookup table
#define BLEP_ORDERS 4   // 0 = impulse, 1 = step, 2 = slope change, 3 = curvature change

typedef struct _elliptic_blep{
    float re[BLEP_POLES], im[BLEP_POLES];
    float coeff_re[BLEP_ORDERS][BLEP_POLES], coeff_im[BLEP_ORDERS][BLEP_POLES];
    float pole_re[BLEP_STEPS+1][BLEP_POLES], pole_im[BLEP_STEPS+1][BLEP_POLES]; // pole^(s/BLEP_STEPS)
}t_elliptic_blep;

// Sets up the filter for all n channels in b, keeping their state
static void elliptic_blep_create(t_elliptic_blep *b, int n, double sr){
    static const double poles[BLEP_POLES][2] = {
        {-19.99999999999999, 0}, {-6297.997056605768, 0},
        {-10.000000000000018, 17.32050807568877}, {-5561.9825585455355, 7721.564144482811},
        {-3936.722737570645, 13650.19780181135}, {-2348.139919172614, 17360.27161948123},
        {-1177.5927594532213, 19350.80475283612}, {-351.8363400542262, 20192.23851486371}};
    static const double blep[BLEP_POLES][2] = {
        {-0.13806045240640685, 0}, {10325.399897117604, 0},
        {-0.13756831963707938, 0.07999191657476068}, {-16453.622887215584, -7298.69713359616},
        {7771.017375184153, 9555.136477869532}, {-825.4284981496819, -6790.77302673455},
        {-1529.6256419632844, 2560.172369638269}, {755.24579892029, -310.3432567202606}};
    static const double impulse[BLEP_POLES][2] = {
        {0, 0}, {10260.028875848622, 0},
        {0, 0}, {-16437.986654210414, -7224.765894589258},
        {7790.757942542475, 9526.642450546504}, {-840.5346697230617, -6786.810488746716},
        {-1524.1587677330679, 2562.995919504876}, {754.6036883967192, -311.8275441795608}};
    if(n < 1)
        return;
    // Keep the cutoff below Nyquist at low sample rates
    double w = 6.283185307179586 / (sr > 44100 ? sr : 44100);
    for(int i = 0; i < BLEP_POLES; i++){
        double pr = poles[i][0] * w, pi = poles[i][1] * w;
        for(int s = 0; s <= BLEP_STEPS; s++){
            double t = (double)s / BLEP_STEPS, mag = exp(pr * t);
            b->pole_re[s][i] = mag * cos(pi * t);
            b->pole_im[s][i] = mag * sin(pi * t);
        }
        b->coeff_re[0][i] = impulse[i][0] * w;
        b->coeff_im[0][i] = impulse[i][1] * w;
        // Each integration divides by the pole
        double cr = blep[i][0] * w, ci = blep[i][1] * w, d = pr * pr + pi * pi;
        for(int o = 1; o < BLEP_ORDERS; o++){
            double r = (cr * pr + ci * pi) / d;
            ci = (ci * pr - cr * pi) / d, cr = r;
            b->coeff_re[o][i] = cr, b->coeff_im[o][i] = ci;
        }
    }
    size_t offset = offsetof(t_elliptic_blep, coeff_re);
    for(int c = 1; c < n; c++)
        memcpy((char *)&b[c] + offset, (char *)b + offset, sizeof(t_elliptic_blep) - offset);
}

static inline float elliptic_blep_get(t_elliptic_blep *b){
    float sum = 0;
    for(int i = 0; i < BLEP_POLES; i++)
        sum += b->re[i];
    return(sum);
}

// Advance one sample
static inline void elliptic_blep_step(t_elliptic_blep *b){
    const float *pr = b->pole_re[BLEP_STEPS], *pi = b->pole_im[BLEP_STEPS];
    for(int i = 0; i < BLEP_POLES; i++){
        float re = b->re[i] * pr[i] - b->im[i] * pi[i];
        b->im[i] = b->re[i] * pi[i] + b->im[i] * pr[i];
        b->re[i] = re;
    }
}

// Add a discontinuity of the given order that happened samples_in_past (0-1) ago. For order 1
// 'amount' is the jump in value, for order 2 the change in slope per sample
static void elliptic_blep_add(t_elliptic_blep *b, float amount, int order, float samples_in_past){
    if(!(fabsf(amount) < 1e30f)) // keep NaN and inf out of the filter state
        return;
    const float *cr = b->coeff_re[order], *ci = b->coeff_im[order];
    if(!(samples_in_past > 0)){
        for(int i = 0; i < BLEP_POLES; i++)
            b->re[i] += cr[i] * amount, b->im[i] += ci[i] * amount;
        return;
    }
    float index = (samples_in_past < 0.999999f ? samples_in_past : 0.999999f) * BLEP_STEPS;
    int lo = (int)index;
    float frac = index - lo;
    const float *lr = b->pole_re[lo], *li = b->pole_im[lo], *hr = b->pole_re[lo+1], *hi = b->pole_im[lo+1];
    for(int i = 0; i < BLEP_POLES; i++){
        float pr = (lr[i] + (hr[i] - lr[i]) * frac) * amount, pi = (li[i] + (hi[i] - li[i]) * frac) * amount;
        b->re[i] += cr[i] * pr - ci[i] * pi;
        b->im[i] += cr[i] * pi + ci[i] * pr;
    }
}

// If moving the phase by delta from phase crosses edge, returns how many samples ago that happened, else -1
static float elliptic_blep_crossing(double phase, double delta, double edge){
    double a = floor(phase - edge), b = phase + delta - edge, d = fabs(delta); // b rounds like the caller's phase + delta
    if(delta > 0 && floor(b) > a)
        return((b - floor(b)) / d);
    if(delta < 0 && floor(b) < a)
        return((a - b) / d);
    return(-1);
}

// Root in [0, 1] of c1*u + c2*u^2 + c3*u^3 = level, a cubic that runs from 0 to end there, if it is monotonic, else -1
static inline double elliptic_blep_cubic_root(double c1, double c2, double c3, double level, double end){
    double v = c3 != 0 ? -c2 / (3 * c3) : -1, dir = end > 0 ? 1 : -1;
    if(c1 * dir < 0 || (c1 + 2 * c2 + 3 * c3) * dir < 0 || (v > 0 && v < 1 && (c1 + v * (2 * c2 + 3 * c3 * v)) * dir < 0))
        return(-1);
    double lo = 0, hi = 1, u = fmin(fmax(level / end, 0), 1);
    for(int i = 0; i < 24; i++){ // Newton from the linear guess, bisecting when it leaves the bracket
        double f = (u * (c1 + u * (c2 + u * c3)) - level) * dir, d = (c1 + u * (2 * c2 + 3 * c3 * u)) * dir;
        if(f < 0)
            lo = u;
        else
            hi = u;
        double next = d > 0 ? u - f / d : -1;
        if(!(next >= lo && next <= hi))
            next = (lo + hi) / 2;
        if(fabs(next - u) < 1e-9)
            return(next);
        u = next;
    }
    return(u);
}

// elliptic_blep_crossing along the cubic through the last phase steps d1 and d2, which times smooth phase modulation better
static inline float elliptic_blep_crossing_smooth(double phase, double delta, double d1, double d2, double edge){
    float t = elliptic_blep_crossing(phase, delta, edge);
    if(t < 0)
        return(t);
    double a = phase - edge, level = (delta > 0 ? floor(a + delta) : floor(a)) - a;
    double c2 = (delta - d1) / 2, c3 = (d2 - 2 * d1 + delta) / 6; // through u = -2, -1, 0, 1
    if(fabs(c3) > 8 * fabs(c2)) // a jump two samples ago rather than a curve
        c3 = 0;
    double u = elliptic_blep_cubic_root((delta + d1) / 2 - c3, c2, c3, level, delta);
    return(u < 0 ? t : 1 - u);
}

// Rising sync edge: how many samples ago, or -1. Impulses rising from 0 reset to their value now, signals crossing up
// from below 0 reset to phase 0 at the crossing, once they have been below -0.1 again. 'last' holds the previous 3
// inputs and whether a crossing is armed
static inline float elliptic_blep_sync(float *last, float in, double *reset){
    float t, y0 = last[0], y1 = last[1], y2 = last[2];
    last[0] = y1, last[1] = y2, last[2] = in;
    if(in < -0.1f)
        last[3] = 1;
    if(!(y2 <= 0 && in > 0))
        return(-1);
    if(y2 == 0 && !(y1 < 0)){
        *reset = in;
        return(in <= 1 ? 0 : -1);
    }
    if(!last[3])
        return(-1);
    last[3] = 0, *reset = 0;
    if(y2 == 0) // crossed exactly at the last sample
        return(1);
    t = in / (in - y2);
    double c2 = (in + y1) / 2 - y2, c3 = (4 * c2 - (y0 - y2) - (in - y2) + (y1 - y2)) / 6; // relative to y2
    double u = elliptic_blep_cubic_root((in - y1) / 2 - c3, c2, c3, -y2, in - y2);
    if(u >= 0)
        t = 1 - u;
    return(t >= 0 && t <= 1 ? t : 0);
}
