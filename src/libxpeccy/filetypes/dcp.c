#include "filetypes.h"

// dcu/dcp

typedef struct {
	int t;
	int trk;
	int spt;
	int ssz;
} xDCUInfo;

xDCUInfo dcu_type_tab[] = {
	{0x01, 77, 8, 1024},
	{0x02, 80, 15, 512},
	{0x03, 80, 18, 512},
	{0x04, 80, 8, 512},
	{0x05, 80, 9, 512},
	{0x08, 80, 9, 1024},
	{0x11, 77, 26, 256},
	{0x19, 80, 16, 256},
	{0x21, 80, 26, 256},
	{-1, -1, -1, -1}
};

int loadDCU(Computer* comp, const char* path, int drv) {
	int res = ERR_OK;
	FILE* file = fopen(path, "rb");
	Floppy* flp = comp->dif->flp[drv & 3];
	if (file) {
		int c = fgetc(file) & 0xff;
		xDCUInfo* inf = dcu_type_tab;
		while ((inf->t != -1) && (inf->t != c))
			inf++;
		printf("%.2X\n", inf->t);
		if (inf->t == -1) {
			res = ERR_DCU_TYPE;
		} else {
			char* tmap = malloc(0xa0);
			char* buf = malloc(0x4000);
			fread(tmap, 0xa0, 1, file);	// track map (1:present)
			fgetc(file);			// skip "all tracks storeed" byte
//			flp_eject(flp);
			flp_set_hd(flp, 1);
			flpClearDisk(flp);
			for (int t = 0; t < inf->trk * 2; t++) {
				if (tmap[t] != 0x00) {
					if ((inf->t == 0x11) && (t == 0)) {	// type 0x11 track 0 is different
						fread(buf, 26 * 128, 1, file);
						flp_format_trk(flp, 0, 26, 128, buf);
					} else {
						fread(buf, inf->spt * inf->ssz, 1, file);
						flp_format_trk(flp, t, inf->spt, inf->ssz, buf);
					}
				} else {
					flpClearTrack(flp, t);
				}
			}
			free(buf);
			free(tmap);
			flp_insert(flp, path);
		}
		fclose(file);
	} else {
		res = ERR_CANT_OPEN;
	}
	return res;
}
