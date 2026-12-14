#include "filetypes.h"

#include <string.h>

// hdm is 77cyl*2hd*8sec*1024bytes plain sectors data image
// hd5 - 80/2/15/512 (HD)
// hd4 - 80/2/18/512 (HD)
// dd6 - 80/2/8/512 (DD)
// dd9 - 80/2/9/512 (DD)

int loadHDM(Computer* comp, const char* name, int drv) {
	int err = ERR_OK;
	Floppy* flp = comp->dif->flp[drv & 3];
	FILE* file = fopen(name, "rb");
	if (file) {
		char* buf = malloc(8 * 1024);
		int trk = 0;
		flp_set_hd(flp, 1);
		while(!feof(file) && (trk < 160)) {
			fread(buf, 8 * 1024, 1, file);
			flp_format_trk(flp, trk, 8, 1024, buf);
			trk++;
		}
		flp_insert(flp, name);
		fclose(file);
	} else {
		err = ERR_CANT_OPEN;
	}
	return err;
}
