#include "filetypes.h"

// pc98xx disk image
// +0	4	1
// +4	4	track size / disk format word
// +8	4	tracks count
// +256	...	raw data

int loadFIM(Computer* comp, const char* path, int drv) {
	int res = ERR_OK;
	FILE* file = fopen(path, "rb");
	Floppy* flp = comp->dif->flp[drv & 3];
	int tsz;
	int tcn;
	if (file) {
		tsz = fgeti(file);
		flp_set_hd(flp, 1);
		if (tsz == 1) {
			tsz = fgeti(file);
			tcn = fgeti(file);
			char* buf = malloc(tsz);
			fseek(file, 0x100, SEEK_SET);
			flpClearDisk(flp);
			for (int tn = 0; tn < tcn; tn++) {
				fread(buf, tsz, 1, file);
				flp_format_trk(flp, tn, 8, 1024, buf);		// TODO: calculate sectors count/size
			}
			free(buf);
//			flp_eject(flp);
			flp_insert(flp, path);
		} else {
			res = ERR_FIM_SIGN;
		}
		fclose(file);
	} else {
		res = ERR_CANT_OPEN;
	}
	return res;
}
