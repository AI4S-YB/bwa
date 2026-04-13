#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "ksw.h"
#include "ksw2.h"

#ifdef __SSE2__
#include <emmintrin.h>
#if defined(__GNUC__) || defined(__clang__)
#include <immintrin.h>
#endif
#ifdef __SSE4_1__
#include <smmintrin.h>
#endif
#endif

#ifdef USE_MALLOC_WRAPPERS
#  include "malloc_wrap.h"
#endif

static int ksw_extend2_diag_score(int m, const int8_t *mat)
{
	int k, limit = m < 4 ? m : 4, diag = mat[0];
	for (k = 1; k < limit; ++k)
		if (mat[k * m + k] != diag) return 0;
	return diag;
}

typedef struct {
	unsigned long long calls;
	unsigned long long rows;
	unsigned long long setup_ns;
	unsigned long long score_ns;
	unsigned long long dp_ns;
	unsigned long long exact_ns;
	unsigned long long total_ns;
	unsigned long long bucket_calls[4];
	unsigned long long bucket_total_ns[4];
} ksw_sse2dp_profile_t;

static ksw_sse2dp_profile_t g_ksw_sse2dp_profile;

static unsigned long long ksw_sse2dp_now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

static int ksw_sse2dp_profile_enabled(void)
{
	static int cached = -1;
	const char *env;
	if (cached >= 0) return cached;
	env = getenv("BWA_KSW_SSE2DP_PROFILE");
	cached = env && env[0] && strcmp(env, "0") != 0 ? 1 : 0;
	return cached;
}

static int ksw_sse2dp_bucket_index(int span)
{
	if (span <= 128) return 0;
	if (span <= 256) return 1;
	if (span <= 512) return 2;
	return 3;
}

static void ksw_sse2dp_profile_report(void)
{
	ksw_sse2dp_profile_t p = g_ksw_sse2dp_profile;
	if (!ksw_sse2dp_profile_enabled() || p.calls == 0) return;
	fprintf(stderr,
		"[ksw_sse2dp] calls=%llu rows=%llu setup=%.3f score=%.3f dp=%.3f exact=%.3f total=%.3f sec\n",
		p.calls, p.rows,
		p.setup_ns / 1e9, p.score_ns / 1e9, p.dp_ns / 1e9, p.exact_ns / 1e9, p.total_ns / 1e9);
	fprintf(stderr,
		"[ksw_sse2dp] span<=128 calls=%llu total=%.3f sec | <=256 calls=%llu total=%.3f sec | <=512 calls=%llu total=%.3f sec | >512 calls=%llu total=%.3f sec\n",
		p.bucket_calls[0], p.bucket_total_ns[0] / 1e9,
		p.bucket_calls[1], p.bucket_total_ns[1] / 1e9,
		p.bucket_calls[2], p.bucket_total_ns[2] / 1e9,
		p.bucket_calls[3], p.bucket_total_ns[3] / 1e9);
}

static void ksw_sse2dp_profile_init(void)
{
	static int inited = 0;
	if (!inited && ksw_sse2dp_profile_enabled()) {
		atexit(ksw_sse2dp_profile_report);
		inited = 1;
	}
}

int ksw_extend2_sse2dp_supported(int qlen, int tlen, int m, const int8_t *mat, int o_del, int e_del, int o_ins, int e_ins, int h0)
{
#if defined(__SSE2__)
	int diag;
	(void)qlen; (void)tlen;
	if (o_del != o_ins || e_del != e_ins) return 0;
	if (h0 < 0) return 0;
	diag = ksw_extend2_diag_score(m, mat);
	if (diag <= 0) return 0;
	if (h0 % diag != 0) return 0;
	return 1;
#else
	(void)qlen; (void)tlen; (void)m; (void)mat; (void)o_del; (void)e_del; (void)o_ins; (void)e_ins; (void)h0;
	return 0;
#endif
}

int ksw_extend2_sse2dp_is_direct(void)
{
	return 1;
}

#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
__attribute__((target("avx2")))
static int ksw_sse2dp_exactmax_avx2(int st0, int en0, int32_t *H, const uint8_t *v8, int qe, int32_t *max_H, int32_t *max_t)
{
	int t, limit;
	__m256i maxH = _mm256_set1_epi32(*max_H);
	__m256i maxT = _mm256_set1_epi32(*max_t);
	const __m256i inc = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
	const __m256i qe_ = _mm256_set1_epi32(qe);

	limit = st0 + ((en0 - st0) / 8) * 8;
	for (t = st0; t < limit; t += 8) {
		__m256i H1 = _mm256_loadu_si256((__m256i*)&H[t]);
		__m128i v8x8 = _mm_loadl_epi64((const __m128i*)&v8[t]);
		__m256i vv = _mm256_cvtepu8_epi32(v8x8);
		__m256i idx = _mm256_add_epi32(_mm256_set1_epi32(t), inc);
		__m256i mask;
		H1 = _mm256_add_epi32(H1, vv);
		H1 = _mm256_sub_epi32(H1, qe_);
		_mm256_storeu_si256((__m256i*)&H[t], H1);
		mask = _mm256_cmpgt_epi32(H1, maxH);
		maxH = _mm256_blendv_epi8(maxH, H1, mask);
		maxT = _mm256_blendv_epi8(maxT, idx, mask);
	}
	{
		int32_t HH[8], TT[8];
		int i;
		_mm256_storeu_si256((__m256i*)HH, maxH);
		_mm256_storeu_si256((__m256i*)TT, maxT);
		for (i = 0; i < 8; ++i)
			if (*max_H < HH[i]) *max_H = HH[i], *max_t = TT[i];
	}
	return t;
}
#endif

int ksw_extend2_sse2dp(int qlen, const uint8_t *query, int tlen, const uint8_t *target,
	int m, const int8_t *mat, int o_del, int e_del, int o_ins, int e_ins,
	int w, int end_bonus, int zdrop, int h0,
	int *qle, int *tle, int *gtle, int *gscore, int *max_off)
{
#if defined(__SSE2__)
	unsigned long long t_total0 = 0, t0 = 0;
	int r, t, qe = o_del + e_del, tlen_, qlen_, last_st, last_en, wl, wr, max_sc, min_sc;
	int32_t *H = 0;
	uint8_t *qr, *sf, *mem;
	__m128i q_, qe2_, zero_, sc_mch_, sc_mis_, sc_N_, m1_, max_sc_;
	__m128i *u, *v, *x, *y, *s;
	int diag = ksw_extend2_diag_score(m, mat);
	int prefix = diag > 0 ? h0 / diag : 0;
	int qlen2 = qlen + prefix, tlen2 = tlen + prefix;
	ksw_extz_t ez;
	int tq, tt;

#define __dp_code_block1 \
	z = _mm_add_epi8(_mm_load_si128(&s[t]), qe2_); \
	xt1 = _mm_load_si128(&x[t]); \
	tmp = _mm_srli_si128(xt1, 15); \
	xt1 = _mm_or_si128(_mm_slli_si128(xt1, 1), x1_); \
	x1_ = tmp; \
	vt1 = _mm_load_si128(&v[t]); \
	tmp = _mm_srli_si128(vt1, 15); \
	vt1 = _mm_or_si128(_mm_slli_si128(vt1, 1), v1_); \
	v1_ = tmp; \
	a = _mm_add_epi8(xt1, vt1); \
	ut = _mm_load_si128(&u[t]); \
	b = _mm_add_epi8(_mm_load_si128(&y[t]), ut)

#define __dp_code_block2 \
	z = _mm_max_epu8(z, b); \
	z = _mm_min_epu8(z, max_sc_); \
	_mm_store_si128(&u[t], _mm_sub_epi8(z, vt1)); \
	_mm_store_si128(&v[t], _mm_sub_epi8(z, ut)); \
	z = _mm_sub_epi8(z, q_); \
	a = _mm_sub_epi8(a, z); \
	b = _mm_sub_epi8(b, z)

	memset(&ez, 0, sizeof(ez));
	ksw_reset_extz(&ez);
	ksw_sse2dp_profile_init();
	if (ksw_sse2dp_profile_enabled()) t_total0 = t0 = ksw_sse2dp_now_ns();
	(void)o_ins; (void)e_ins;
	if (m <= 0 || qlen2 <= 0 || tlen2 <= 0) return 0;
	if (w < 0) w = tlen2 > qlen2? tlen2 : qlen2;
	wl = wr = w;
	tlen_ = (tlen2 + 15) / 16;
	qlen_ = (qlen2 + 15) / 16;
	for (t = 1, max_sc = mat[0], min_sc = mat[1]; t < m * m; ++t) {
		max_sc = max_sc > mat[t]? max_sc : mat[t];
		min_sc = min_sc < mat[t]? min_sc : mat[t];
	}
	if (w >= 0) {
		int max_ins = (int)((double)(qlen2 * max_sc + end_bonus - o_del) / e_del + 1.);
		int max_del = (int)((double)(qlen2 * max_sc + end_bonus - o_del) / e_del + 1.);
		max_ins = max_ins > 1 ? max_ins : 1;
		max_del = max_del > 1 ? max_del : 1;
		w += prefix;
		w = w < max_ins ? w : max_ins;
		w = w < max_del ? w : max_del;
		wl = wr = w;
	}
	if (-min_sc > 2 * (o_del + e_del)) return 0;

	zero_   = _mm_set1_epi8(0);
	q_      = _mm_set1_epi8(o_del);
	qe2_    = _mm_set1_epi8((o_del + e_del) * 2);
	sc_mch_ = _mm_set1_epi8(mat[0]);
	sc_mis_ = _mm_set1_epi8(mat[1]);
	sc_N_   = mat[m*m-1] == 0? _mm_set1_epi8(-e_del) : _mm_set1_epi8(mat[m*m-1]);
	m1_     = _mm_set1_epi8(m - 1);
	max_sc_ = _mm_set1_epi8(mat[0] + (o_del + e_del) * 2);

	mem = (uint8_t*)kcalloc(0, tlen_ * 6 + qlen_ + 1, 16);
	u = (__m128i*)(((size_t)mem + 15) >> 4 << 4);
	v = u + tlen_;
	x = v + tlen_;
	y = x + tlen_;
	s = y + tlen_;
	sf = (uint8_t*)(s + tlen_);
	qr = sf + tlen_ * 16;
	H = (int32_t*)malloc(tlen_ * 16 * 4);
	for (t = 0; t < tlen_ * 16; ++t) H[t] = KSW_NEG_INF;

	for (t = 0; t < qlen; ++t) qr[t] = query[qlen - 1 - t];
	for (; t < qlen2; ++t) qr[t] = 0;
	memset(sf, 0, prefix);
	memcpy(sf + prefix, target, tlen);
	if (ksw_sse2dp_profile_enabled())
		__sync_fetch_and_add(&g_ksw_sse2dp_profile.setup_ns, ksw_sse2dp_now_ns() - t0);

	for (r = 0, last_st = last_en = -1; r < qlen2 + tlen2 - 1; ++r) {
		unsigned long long t_score0 = 0, t_dp0 = 0, t_exact0 = 0;
		int st = 0, en = tlen2 - 1, st0, en0, st_, en_;
		int8_t x1, v1;
		uint8_t *qrr = qr + (qlen2 - 1 - r), *u8 = (uint8_t*)u, *v8 = (uint8_t*)v;
		__m128i x1_, v1_;
		if (st < r - qlen2 + 1) st = r - qlen2 + 1;
		if (en > r) en = r;
		if (st < (r-wr+1)>>1) st = (r-wr+1)>>1;
		if (en > (r+wl)>>1) en = (r+wl)>>1;
		if (st > en) break;
		st0 = st, en0 = en;
		st = st / 16 * 16;
		en = (en + 16) / 16 * 16 - 1;
		if (st > 0) {
			if (st - 1 >= last_st && st - 1 <= last_en)
				x1 = ((uint8_t*)x)[st - 1], v1 = v8[st - 1];
			else x1 = v1 = 0;
		} else x1 = 0, v1 = r? o_del : 0;
		if (en >= r) ((uint8_t*)y)[r] = 0, u8[r] = r? o_del : 0;
		if (ksw_sse2dp_profile_enabled()) t_score0 = ksw_sse2dp_now_ns();
		for (t = st0; t <= en0; t += 16) {
			__m128i sq, stv, tmp, mask;
			sq = _mm_loadu_si128((__m128i*)&sf[t]);
			stv = _mm_loadu_si128((__m128i*)&qrr[t]);
			mask = _mm_or_si128(_mm_cmpeq_epi8(sq, m1_), _mm_cmpeq_epi8(stv, m1_));
			tmp = _mm_cmpeq_epi8(sq, stv);
#ifdef __SSE4_1__
			tmp = _mm_blendv_epi8(sc_mis_, sc_mch_, tmp);
			tmp = _mm_blendv_epi8(tmp, sc_N_, mask);
#else
			tmp = _mm_or_si128(_mm_andnot_si128(tmp, sc_mis_), _mm_and_si128(tmp, sc_mch_));
			tmp = _mm_or_si128(_mm_andnot_si128(mask, tmp), _mm_and_si128(mask, sc_N_));
#endif
			_mm_storeu_si128((__m128i*)((uint8_t*)s + t), tmp);
		}
		if (ksw_sse2dp_profile_enabled()) {
			__sync_fetch_and_add(&g_ksw_sse2dp_profile.score_ns, ksw_sse2dp_now_ns() - t_score0);
			t_dp0 = ksw_sse2dp_now_ns();
		}
		x1_ = _mm_cvtsi32_si128(x1);
		v1_ = _mm_cvtsi32_si128(v1);
		st_ = st / 16; en_ = en / 16;
		for (t = st_; t <= en_; ++t) {
			__m128i z, a, b, xt1, vt1, ut, tmp;
			__dp_code_block1;
#ifdef __SSE4_1__
			z = _mm_max_epi8(z, a);
#else
			z = _mm_and_si128(z, _mm_cmpgt_epi8(z, zero_));
			z = _mm_max_epu8(z, a);
#endif
			__dp_code_block2;
#ifdef __SSE4_1__
			_mm_store_si128(&x[t], _mm_max_epi8(a, zero_));
			_mm_store_si128(&y[t], _mm_max_epi8(b, zero_));
#else
			tmp = _mm_cmpgt_epi8(a, zero_);
			_mm_store_si128(&x[t], _mm_and_si128(a, tmp));
			tmp = _mm_cmpgt_epi8(b, zero_);
			_mm_store_si128(&y[t], _mm_and_si128(b, tmp));
#endif
		}
		if (ksw_sse2dp_profile_enabled()) {
			__sync_fetch_and_add(&g_ksw_sse2dp_profile.dp_ns, ksw_sse2dp_now_ns() - t_dp0);
			t_exact0 = ksw_sse2dp_now_ns();
		}
		{
			int32_t max_H, max_t;
			int32_t HH[4], tt[4], en1 = st0 + (en0 - st0) / 4 * 4, i;
			__m128i max_H_, max_t_, qe_;
			if (r > 0) {
				max_H = H[en0] = en0 > 0? H[en0-1] + u8[en0] - qe : H[en0] + v8[en0] - qe;
				max_t = en0;
#if 0 && defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
				if (__builtin_cpu_supports("avx2")) {
					t = ksw_sse2dp_exactmax_avx2(st0, en0, H, v8, qe, &max_H, &max_t);
					for (; t < en0; ++t) {
						H[t] += (int32_t)v8[t] - qe;
						if (H[t] > max_H) max_H = H[t], max_t = t;
					}
				} else
#endif
				{
					max_H_ = _mm_set1_epi32(max_H);
					max_t_ = _mm_set1_epi32(max_t);
					qe_ = _mm_set1_epi32(qe);
					for (t = st0; t < en1; t += 4) {
					__m128i H1, tmp, t_;
					H1 = _mm_loadu_si128((__m128i*)&H[t]);
					t_ = _mm_setr_epi32(v8[t], v8[t+1], v8[t+2], v8[t+3]);
					H1 = _mm_add_epi32(H1, t_);
					H1 = _mm_sub_epi32(H1, qe_);
					_mm_storeu_si128((__m128i*)&H[t], H1);
					t_ = _mm_set1_epi32(t);
					tmp = _mm_cmpgt_epi32(H1, max_H_);
#ifdef __SSE4_1__
					max_H_ = _mm_blendv_epi8(max_H_, H1, tmp);
					max_t_ = _mm_blendv_epi8(max_t_, t_, tmp);
#else
					max_H_ = _mm_or_si128(_mm_and_si128(tmp, H1), _mm_andnot_si128(tmp, max_H_));
					max_t_ = _mm_or_si128(_mm_and_si128(tmp, t_), _mm_andnot_si128(tmp, max_t_));
#endif
					}
					_mm_storeu_si128((__m128i*)HH, max_H_);
					_mm_storeu_si128((__m128i*)tt, max_t_);
					for (i = 0; i < 4; ++i)
						if (max_H < HH[i]) max_H = HH[i], max_t = tt[i] + i;
					for (; t < en0; ++t) {
						H[t] += (int32_t)v8[t] - qe;
						if (H[t] > max_H) max_H = H[t], max_t = t;
					}
				}
			} else H[0] = v8[0] - qe - qe, max_H = H[0], max_t = 0;
			if (en0 == tlen2 - 1 && H[en0] > ez.mte)
				ez.mte = H[en0], ez.mte_q = r - en0;
			if (r - st0 == qlen2 - 1 && H[st0] > ez.mqe)
				ez.mqe = H[st0], ez.mqe_t = st0;
			if (ksw_apply_zdrop(&ez, 1, max_H, r, max_t, zdrop, e_del)) break;
			if (r == qlen2 + tlen2 - 2 && en0 == tlen2 - 1)
				ez.score = H[tlen2 - 1];
		}
		if (ksw_sse2dp_profile_enabled()) {
			__sync_fetch_and_add(&g_ksw_sse2dp_profile.exact_ns, ksw_sse2dp_now_ns() - t_exact0);
			__sync_fetch_and_add(&g_ksw_sse2dp_profile.rows, 1);
		}
		last_st = st; last_en = en;
	}

	free(mem);
	free(H);
	tq = ez.max_q + 1 - prefix;
	tt = ez.max_t + 1 - prefix;
	if (qle) *qle = tq > 0 ? tq : 0;
	if (tle) *tle = tt > 0 ? tt : 0;
	if (gscore) *gscore = ez.mqe < 0 ? -1 : ez.mqe;
	if (gtle) *gtle = ez.mqe < 0 ? 0 : (ez.mqe_t + 1 - prefix > 0 ? ez.mqe_t + 1 - prefix : 0);
	if (max_off) {
		int dq = tq > 0 ? tq : 0;
		int dt = tt > 0 ? tt : 0;
		*max_off = abs(dq - dt);
	}
	if (ksw_sse2dp_profile_enabled()) {
		int bucket = ksw_sse2dp_bucket_index(qlen + tlen);
		unsigned long long total_ns = ksw_sse2dp_now_ns() - t_total0;
		__sync_fetch_and_add(&g_ksw_sse2dp_profile.calls, 1);
		__sync_fetch_and_add(&g_ksw_sse2dp_profile.total_ns, total_ns);
		__sync_fetch_and_add(&g_ksw_sse2dp_profile.bucket_calls[bucket], 1);
		__sync_fetch_and_add(&g_ksw_sse2dp_profile.bucket_total_ns[bucket], total_ns);
	}
	return ez.max;
#else
	(void)qlen; (void)query; (void)tlen; (void)target; (void)m; (void)mat; (void)o_del; (void)e_del; (void)o_ins; (void)e_ins; (void)w; (void)end_bonus; (void)zdrop; (void)h0; (void)qle; (void)tle; (void)gtle; (void)gscore; (void)max_off;
	return 0;
#endif
}
