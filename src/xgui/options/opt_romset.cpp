#include "opt_romset.h"

#include <QDir>
#include <QDebug>

// ROMSET EDITOR

void fillRFBox(QComboBox*, QStringList);
std::string getRFText(QComboBox*);

xRomsetEditor::xRomsetEditor(QWidget* par):QDialog(par) {
	ui.setupUi(this);
	ui.cbFile->setDir(conf.path.romDir.c_str());
	connect(ui.rse_apply, SIGNAL(clicked()), this, SLOT(store()));
	connect(ui.rse_cancel, SIGNAL(clicked()), this, SLOT(hide()));
}

void xRomsetEditor::edit(xRomFile f) {
	xrf = f;
	ui.cbFile->setCurrentFile(f.name.c_str());
	ui.cbFoffset->setValue(f.foffset);
	ui.cbFsize->setValue(f.fsize);
	ui.cbRoffset->setValue(f.roffset);
	show();
}

void xRomsetEditor::store() {
	xrf.name = std::string(ui.cbFile->currentFile().toLocal8Bit().data());
	if (xrf.name.empty()) return;
	xrf.foffset = ui.cbFoffset->value();
	xrf.fsize = ui.cbFsize->value();
	xrf.roffset = ui.cbRoffset->value();
	emit complete(xrf);
	hide();
}

// MODEL

static xRomset initrs;

xRomsetModel::xRomsetModel(QObject* p):xTableModel(p) {
	initrs.fntFile.clear();
	initrs.gsFile.clear();
	initrs.name.clear();
	initrs.roms.clear();
	rset = &initrs;
}

int xRomsetModel::columnCount(const QModelIndex& idx) const {
	if (idx.isValid()) return 0;
	return 5;
}

int xRomsetModel::rowCount(const QModelIndex& idx) const {
	if (idx.isValid()) return 0;
	return rset->roms.size() + 6;
}

QVariant xRomsetModel::headerData(int sect, Qt::Orientation ori, int role) const {
	QVariant res;
	if (ori != Qt::Horizontal) return res;
	if (role != Qt::DisplayRole) return res;
	switch (sect) {
		case 0: res = "Type"; break;
		case 1: res = "File"; break;
		case 2: res = "Offset (KB)"; break;
		case 3: res = "Size (KB)"; break;
		case 4: res = "Pos (KB)"; break;
	}
	return res;
}

QVariant xRomsetModel::data(const QModelIndex& idx, int role) const {
	QVariant res;
	QFileInfo inf;
	std::string buf;
	if (!idx.isValid()) return res;
	int row = idx.row();
	int col = idx.column();
	if ((row < 0) || (row >= rowCount())) return res;
	if ((col < 0) || (col >= columnCount())) return res;
	int rlsz = (int)rset->roms.size();
	switch (role) {
		case Qt::DisplayRole:
			switch(col) {
				case 0:
					if (row < rlsz) {
						res = "ROM";
					} else switch (row - rlsz) {
						case 0: res = "GS"; break;
						case 1: res = "Font"; break;
						case 2: res = "VGA"; break;
						case 3: res = "SND"; break;
						case 4: res = "FDC"; break;
						case 5: res = "HDC"; break;
						default: res = "???"; break;
					}
					/*
					if (row == rlsz) {
						res = "GS";
					} else if (row == rlsz+1) {
						res = "Font";
					} else if (row == rlsz+2) {
						res = "VGA";
					} else if (row == rlsz+3) {
						res = "SND";
					} else if (row == rlsz+4) {
						res = "FDC";
					} else if (row == rlsz+5) {
						res = "HDC";
					}
					*/
					break;
				case 1:
					if (row < rlsz) {
						res = QString(rset->roms[row].name.c_str());
					} else switch (row - rlsz) {
						case 0: res = QString(rset->gsFile.c_str()); break;
						case 1: res = QString(rset->fntFile.c_str()); break;
						case 2: res = QString(rset->vBiosFile.c_str()); break;
						case 3: res = QString(rset->sBiosFile.c_str()); break;
						case 4: res = QString(rset->fBiosFile.c_str()); break;
						case 5: res = QString(rset->hBiosFile.c_str()); break;
					}
					/*
					if (row == rlsz) {
						res = QString(rset->gsFile.c_str());
					} else if (row == rlsz+1) {
						res = QString(rset->fntFile.c_str());
					} else if (row == rlsz+2) {
						res = QString(rset->vBiosFile.c_str());
					} else if (row == rlsz+3) {
						res = QString(rset->sBiosFile.c_str());
					}
					*/
					break;
				case 2:
					if (row >= rlsz) break;
					res = rset->roms[row].foffset;
					break;
				case 3:
					if (row >= rlsz) break;
					if (rset->roms[row].fsize > 0) {
						res = rset->roms[row].fsize;
					} else {
						buf = conf.path.romDir + SLASH + rset->roms[row].name;
						inf.setFile(tr(buf.c_str()));
						res = QString("( %0 )").arg(inf.size() >> 10);
					}
					break;
				case 4:
					if (row >= rlsz) break;
					res = rset->roms[row].roffset;
					break;
			}
			break;
	}
	return res;
}

void xRomsetModel::fill(xRomset* rs) {
	xRomFile trf;
	int i;
	int mx = rs->roms.size();
	int cha;
	do {
		cha = 0;
		for (i = 0; i < mx - 1; i++) {
			if (rs->roms[i].roffset > rs->roms[i+1].roffset) {
				trf = rs->roms[i];
				rs->roms[i] = rs->roms[i+1];
				rs->roms[i+1] = trf;
				cha = 1;
			}
		}
	} while (cha);
	rset = rs;
	endResetModel();
}
