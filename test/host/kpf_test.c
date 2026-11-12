/*
 * kpf_test.c -- host test: amiga/kpf_amiga.c against the player's own
 * Doom64.kpf (dist/Doom64, from `gmake gog-data`; never committed).
 *
 *   cc -O1 -Itest/host/stub -Iamiga -o build/kpf_test test/host/kpf_test.c && build/kpf_test
 *   Doom64Lang=german build/kpf_test
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "thirdparty/stb_image.h"

#include "../../amiga/kpf_amiga.c"

char *I_FindDataFile(char *file)
{
	char *p = malloc(256);
	snprintf(p, 256, "dist/Doom64/%s", file);
	return p;
}

int main(void)
{
	static const char *keys[] = { "$map_name_01", "$map_name_33", "$map_name_40", "$m_lost_levels",
				      "$cluster_text_2", "$no_such_key", "plain" };
	unsigned i;
	int bad = 0;

	for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		const char *v = Amiga_Localize(keys[i]);
		const unsigned char *c;

		printf("%-16s -> [%s]\n", keys[i], v);
		for (c = (const unsigned char *) v; *c; c++)
			if (*c >= 0x80)
				bad = 1;
	}
	if (strcmp(Amiga_Localize("$map_name_01"), "Staging Area") != 0 && !getenv("Doom64Lang"))
		bad = 1;
	printf(bad ? "FAIL\n" : "ok\n");
	return bad;
}
