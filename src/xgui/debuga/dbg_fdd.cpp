#include "dbg_widgets.h"

xFDDWidget::xFDDWidget(QString i, QString t, QWidget* p):xDockWidget(i,t,p) {
	QWidget* wid = new QWidget;
	setWidget(wid);
	ui.setupUi(wid);
	setObjectName("FDCWIDGET");
	hwList << HWG_ZX << HWG_PC << HWG_BK << HWG_PC98XX;

	connect(ui.cbFddNr, SIGNAL(currentIndexChanged(int)), this, SLOT(draw()));
}

void xFDDWidget::draw() {
	Computer* comp = conf.prof.cur->zx;
	FDC* fdc = (ui.cbFddNr->currentIndex() == 1) ? comp->dif->fdc2 : comp->dif->fdc;
	ui.fdcBusyL->setText(fdc->idle ? "0" : "1");
	ui.fdcComL->setText(fdc->idle ? "--" : gethexbyte(fdc->com));
	ui.fdcIrqL->setText(fdc->irq ? "1" : "0");
	ui.fdcDrqL->setText(fdc->drq ? "1" : "0");
	ui.fdcTrkL->setText(gethexbyte(fdc->trk));
	ui.fdcSecL->setText(gethexbyte(fdc->sec));
	ui.fdcHeadL->setText(fdc->side ? "1" : "0");
	ui.fdcDataL->setText(gethexbyte(fdc->data));
	ui.fdcStateL->setText(gethexbyte(fdc->state));
	ui.fdcSr0L->setText(gethexbyte(fdc->sr0));
	ui.fdcSr1L->setText(gethexbyte(fdc->sr1));
	ui.fdcSr2L->setText(gethexbyte(fdc->sr2));
	ui.flpCRC->setText(gethexword(fdc->crc));
	ui.flpInt->setText(fdc->intr ? "1" : "0");
	ui.flpDma->setText(fdc->dma ? "1" : "0");
	ui.flpIntEn->setText(comp->dif->inten ? "1" : "0");
	ui.flpIns->setText(fdc->flp->insert ? "1" : "0");
	ui.flpDoor->setText(fdc->flp->door ? "1" : "0");

	ui.flpCurL->setText(QString(QChar(('A' + fdc->flp->id) & 0xff)));
	ui.flpRdyL->setText(fdc->flp->rdy ? "1" : "0");
	ui.flpTrkL->setText(gethexbyte(fdc->flp->trk));
	ui.flpPosL->setText(gethexword(fdc->flp->pos));
	ui.flpIdxL->setText(fdc->flp->index ? "1" : "0");
	ui.flpDataL->setText(fdc->flp->insert ? gethexbyte(flpRd(fdc->flp, fdc->side)): "--"); fdc->flp->rd = 0;
	ui.flpMotL->setText(fdc->flp->motor ? "1" : "0");
}
