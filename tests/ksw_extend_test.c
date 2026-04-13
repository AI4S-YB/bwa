#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ksw.h"

typedef struct {
	int score, qle, tle, gtle, gscore, max_off;
} extend_result_t;

static void init_dna_mat(int8_t mat[25], int a, int b)
{
	int i, j, k;
	for (i = k = 0; i < 4; ++i) {
		for (j = 0; j < 4; ++j)
			mat[k++] = i == j ? a : -b;
		mat[k++] = -1;
	}
	for (j = 0; j < 5; ++j) mat[k++] = -1;
}

static void fill_seq(uint8_t *seq, int len, int step, int offset)
{
	int i;
	for (i = 0; i < len; ++i)
		seq[i] = (uint8_t)((i * step + offset) & 3);
}

static void mutate_seq(uint8_t *seq, int len, int stride, int xor_mask)
{
	int i;
	for (i = stride; i < len; i += stride)
		seq[i] = (uint8_t)((seq[i] ^ xor_mask) & 3);
}

static extend_result_t run_extend_case_full(int qlen, int tlen, int w, int end_bonus, int zdrop, int h0)
{
	int8_t mat[25];
	uint8_t *query, *target;
	extend_result_t out;

	query = (uint8_t*)malloc(qlen);
	target = (uint8_t*)malloc(tlen);
	if (query == 0 || target == 0) {
		fprintf(stderr, "allocation failure\n");
		exit(1);
	}
	init_dna_mat(mat, 2, 5);
	fill_seq(query, qlen, 11, 1);
	fill_seq(target, tlen, 13, 3);
	mutate_seq(query, qlen, 17, 1);
	mutate_seq(target, tlen, 19, 2);

	out.score = ksw_extend2(qlen, query, tlen, target, 5, mat, 5, 1, 5, 1, w, end_bonus, zdrop, h0,
		&out.qle, &out.tle, &out.gtle, &out.gscore, &out.max_off);

	free(query);
	free(target);
	return out;
}

static extend_result_t run_extend_case(int qlen, int tlen, int w, int zdrop, int h0)
{
	return run_extend_case_full(qlen, tlen, w, 0, zdrop, h0);
}

static extend_result_t run_extend_case_backend_full(const char *backend, int qlen, int tlen, int w, int end_bonus, int zdrop, int h0)
{
	setenv("BWA_KSW_BACKEND", backend, 1);
	return run_extend_case_full(qlen, tlen, w, end_bonus, zdrop, h0);
}

static extend_result_t run_extend_case_backend(const char *backend, int qlen, int tlen, int w, int zdrop, int h0)
{
	return run_extend_case_backend_full(backend, qlen, tlen, w, 0, zdrop, h0);
}

static int same_extend_result(const extend_result_t *a, const extend_result_t *b)
{
	return a->score == b->score &&
	       a->qle == b->qle &&
	       a->tle == b->tle &&
	       a->gtle == b->gtle &&
	       a->gscore == b->gscore &&
	       a->max_off == b->max_off;
}

int main(void)
{
	int i;
	extend_result_t ref, cur;

	ref = run_extend_case(160, 176, 50, 100, 40);
	for (i = 0; i < 128; ++i) {
		cur = run_extend_case(160, 176, 50, 100, 40);
		if (!same_extend_result(&ref, &cur)) {
			fprintf(stderr, "repeat case mismatch at iteration %d\n", i);
			return 1;
		}
	}

	ref = run_extend_case(87, 121, 32, 60, 24);
	for (i = 0; i < 128; ++i) {
		cur = run_extend_case(87, 121, 32, 60, 24);
		if (!same_extend_result(&ref, &cur)) {
			fprintf(stderr, "secondary case mismatch at iteration %d\n", i);
			return 1;
		}
	}

	ref = run_extend_case_backend("scalar", 160, 176, 50, 100, 40);
	if (strcmp(ksw_extend2_backend_name(), "scalar") != 0) {
		fprintf(stderr, "scalar backend selection failed\n");
		return 1;
	}
	cur = run_extend_case_backend("avx2", 160, 176, 50, 100, 40);
	if (strcmp(ksw_extend2_backend_name(), "avx2") == 0 && !same_extend_result(&ref, &cur)) {
		fprintf(stderr, "scalar vs avx2 mismatch\n");
		return 1;
	}

	puts("ksw_extend2 repeatability ok");
	return 0;
}
