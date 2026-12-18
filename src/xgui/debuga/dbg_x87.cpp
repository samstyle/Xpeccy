#include "dbg_widgets.h"
#include "../../libxpeccy/cpu/x86/i80286.h"

x87Widget::x87Widget(QString i, QString t, QWidget* p):xDockWidget(i,t,p) {
	QWidget* wid = new QWidget;
	setWidget(wid);
	ui.setupUi(wid);
	setObjectName("X87WIDGET");
	hwList << HWG_PC << HWG_PC98XX;
}

void x87Widget::draw() {
	CPU* cpu = conf.prof.cur->zx->cpu;
	char buf[128];

	sprintf(buf, "%Lf", cpu->x87reg[cpu->regX87top & 7]);
	ui.st0->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 1) & 7]);
	ui.st1->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 2) & 7]);
	ui.st2->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 3) & 7]);
	ui.st3->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 4) & 7]);
	ui.st4->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 5) & 7]);
	ui.st5->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 6) & 7]);
	ui.st6->setText(QString(buf));
	sprintf(buf, "%Lf", cpu->x87reg[(cpu->regX87top + 7) & 7]);
	ui.st7->setText(QString(buf));

	ui.cw->setText(gethexword(cpu->regX87cr));
	ui.sw->setText(gethexword(cpu->regX87sr));
}
