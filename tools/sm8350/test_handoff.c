// SPDX-License-Identifier: GPL-2.0-only
/*
 * Run the early FDT handoff on the host.
 *   test_handoff <firmware.dtb> <out.dtb|-> <board.dtb>...
 * firmware.dtb is /sys/firmware/fdt from a phone running the stock tree.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <libfdt.h>

typedef uint64_t u64;
typedef uint32_t u32;
#define __init
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MARTINI_FDT_HOST_TEST
#include "martini-fdt-handoff.h"

static unsigned char dst[0x40000] __attribute__((aligned(8)));

static void *load(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	void *buf;

	if (!f || fseek(f, 0, SEEK_END) || (long)(*size = ftell(f)) <= 0)
		exit(2);
	rewind(f);
	buf = malloc(*size);
	if (!buf || fread(buf, 1, *size, f) != *size)
		exit(2);
	fclose(f);
	return buf;
}

int main(int argc, char **argv)
{
	size_t stock_size, size;
	void *stock;
	int i, ok = 0;

	if (argc < 4)
		return 2;
	stock = load(argv[1], &stock_size);
	for (i = 3; i < argc; i++) {
		void *stage = load(argv[i], &size);
		int ret = martini_prepare_fdt(dst, sizeof(dst), stage, size, stock, stock_size);

		printf("%s: match=%d ret=%d size=%u\n", argv[i],
		       sm8350_stage_matches(stage, stock), ret,
		       ret ? 0 : fdt_totalsize(dst));
		if (!ret) {
			ok++;
			if (strcmp(argv[2], "-")) {
				FILE *f = fopen(argv[2], "wb");

				if (!f || fwrite(dst, 1, fdt_totalsize(dst), f) != fdt_totalsize(dst))
					return 2;
				fclose(f);
			}
		}
		free(stage);
	}
	return ok == 1 ? 0 : 1;
}
