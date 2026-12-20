#include "filetypes.h"

// d88 can contains multiple disks
// disk header:
// +00	16	disk name
// +10	1	0x00
// +11	9	reserved (0x00)
// +1A	1	b4 = write protected
// +1B	1	media flag (00-2D, 10-2DD, 20-2HD)
// +1C	4	disk size (including headers)
// +20	4*164	tracks offset (0 - unformatted, absent)
// +2a0(2b0)	{tracks}

// track data = multiple sectors

// +00	4	C,H,S,N
// +04	2	sectors/track
// +06	1	b6:DD (mfm)
// +07	1	b4:deleted data flag
// +08	1	FDC status code (00:normal)
// +09	5	reserved (0x00)
// +0E	2	sector data size
// +10	[+0E]	sector data

int loadD88(Computer* comp, const char* name, int drv) {
	int res = ERR_OK;
	FILE* file = fopen(name, "rb");
	Floppy* flp = comp->dif->flp[drv & 3];
	int c;
	int spt,cnt;
	int disksz;
	int len;
	int i;
	size_t ds_pos;
	if (file) {
		ds_pos = ftell(file);
		fseek(file, 0x1a, SEEK_SET);
		c = fgetc(file);
		flp->protect = !!(c & 0x10);
		c = fgetc(file);
		disksz = fgeti(file);
		size_t pos;
		Sector trkImg[256];
		flp_set_hd(flp, 1);
		for (i = 0; i < 160; i++) {
			c = fgeti(file);
			pos = ftell(file);
			if (c != 0) {
				fseek(file, ds_pos + c, SEEK_SET);	// track data pos
				cnt = 0;
				do {
					trkImg[cnt].trk = fgetc(file) & 0xff;
					trkImg[cnt].head = fgetc(file) & 0xff;
					trkImg[cnt].sec = fgetc(file) & 0xff;
					trkImg[cnt].sz = fgetc(file) & 0xff;
					spt = fgetw(file);
					fgetc(file);	// b6:mfm
					trkImg[cnt].type = (fgetc(file) & 0x10) ? 0xf8 : 0xfb;		// sector data marker (deleted/normal)
					fseek(file, 6, SEEK_CUR);
					len = fgetw(file);		// data size
					if (len > 0x1800) {
						fseek(file, len, SEEK_SET);
						memset(trkImg[cnt].data, 0x00, 0x1800);
					} else {
						fread(trkImg[cnt].data, len, 1, file);
					}
					cnt++;
				} while (cnt < spt);
				diskFormTrack(flp, (trkImg[0].trk << 1) | (trkImg[0].head & 1), trkImg, spt);
				fseek(file, pos, SEEK_SET);		// return to tracks offset table
			}
		}
		fclose(file);
//		flp_eject(flp);
		flp_insert(flp, name);
	} else {
		res = ERR_CANT_OPEN;
	}
	return res;
}

int saveD88(Computer* comp, const char* name, int drv) {
	Floppy* flp = comp->dif->flp[drv & 1];
	FILE* file = fopen(name, "wb");
	int err = ERR_OK;
	char buf[2048];
	if (file) {
		memset(buf, 0x20, 16);
		fwrite(buf, 0x10, 1, file);
		memset(buf, 0x00, 10);
		fwrite(buf, 0x0a, 1, file);
		fputc(flp->protect ? 0x10 : 0x00, file);	// write protect flag
		fputc(0x20, file);				// type:2hd
		// 1C:4 - disk data size with header
		// 20:164*4 - tracks data offset (0 - absent)
		size_t dpos = 0x2b0;		// start of tracks data
		int trk;
		int sec;
		int scnt;
		int sdpos;
		int tpos, ssize;
		for (trk = 0; trk < 160; trk++) {
			fseek(file, dpos, SEEK_SET);		// to start of track data
			scnt = 0;
			for (sec = 1; sec < 256; sec++) {
				if (flp->data[trk].map[sec] > 0)
					scnt++;
			}
			fseek(file, 0x20 + trk * 4, SEEK_SET);
			fputi((scnt > 0) ? dpos : 0, file);
			if (scnt > 0) {
				fseek(file, dpos, SEEK_SET);
				// scnt = sectors on track
				for (sec = 1; sec < 256; sec++) {
					sdpos = flp->data[trk].map[sec];
					if (sdpos > 0) {		// sector present
						// calc sector data size (by field id)
						tpos = sdpos;
						while ((flp->data[trk].field[tpos] == 2) || (flp->data[trk].field[tpos] == 3)) {
							tpos++;
						}
						ssize = tpos - sdpos;

						fputc(trk >> 1, file);	// C
						fputc(trk & 1, file);	// H
						fputc(sec, file);	// S
						tpos = 0;
						while ((128 << tpos) < ssize) {
							tpos++;
						}
						fputc(tpos, file);	// N - 0:128, 1:256, 2:512, 3:1024
						fputw(scnt, file);	// sec.count
						fputc(0x00, file);
						fputc((flp->data[trk].field[sdpos] == 3) ? 0x10 : 0x00, file);	// b4:deleted data
						memset(buf, 0x00, 6);	// reserved
						fwrite(buf, 6, 1, file);
						fputw(ssize, file);	// sector data size
						fwrite(&flp->data[trk].byte[sdpos], ssize, 1, file);	// sector data
					}
				}
				dpos = ftell(file);
			}
		}
		fseek(file, 0, SEEK_END);
		tpos = ftell(file);
		fseek(file, 0x1c, SEEK_SET);
		fputi(tpos, file);
		fclose(file);
		flp_set_path(flp, name);
		flp->changed = 0;

	} else {
		err = ERR_CANT_OPEN;
	}
	return err;
}
