#include "filetypes.h"

int loadFDD98(Computer* comp, const char* path, int drv) {
	Floppy* flp = comp->dif->flp[drv & 3];
	FILE* file = fopen(path, "rb");
	int err = ERR_OK;
	char buf[0x4000];
	Sector sec[26];
	int trk;
	int scnt;
	int sn;
	char fb;
	size_t cpos, dpos;
	if (file) {
		fread(buf, 8, 1, file);
		if (memcmp(buf, "VFD", 3)) {
			err = ERR_VFD_SIGN;
		} else {
			fseek(file, 0x88, SEEK_SET);
			trk = fgetw(file);
			flp->protect = !!trk;
			fseek(file, 0xdc, SEEK_SET);
			for (trk = 0; trk < 78; trk++) {
				scnt = 0;
				for (sn = 0; sn < 26; sn++) {
					sec[scnt].trk = fgetc(file);
					if (sec[scnt].trk == 0xff) {
						fseek(file, 11, SEEK_CUR);	// skip sector descriptor
					} else {
						sec[scnt].head = fgetc(file);
						sec[scnt].sec = fgetc(file);
						sec[scnt].sz = fgetc(file);
						fb = fgetc(file);
						sec[scnt].type = fgetc(file) ? 0xfb : 0xf8;
						fgetc(file);	// dd flag
						fgetc(file);	// hd flag
						dpos = fgeti(file);
						if (dpos == 0xffffffff) {
							memset(sec[scnt].data, fb, 0x80 << sec[scnt].sz);
						} else {
							cpos = ftell(file);
							fseek(file, dpos, SEEK_SET);
							fread(sec[scnt].data, 0x80 << sec[scnt].sz, 1, file);
							fseek(file, cpos, SEEK_SET);
						}
						scnt++;
					}
				}
				diskFormTrack(flp, trk, sec, scnt);
			}
		}
		fclose(file);
		flp_insert(flp, path);
	} else {
		err = ERR_CANT_OPEN;
	}
	return err;
}
