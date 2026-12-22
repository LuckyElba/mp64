//---------------------------------------------------------------------------

#ifndef DisassembleOutputH
#define DisassembleOutputH
//---------------------------------------------------------------------------
#include "OutputForm.h"
//---------------------------------------------------------------------------
//    Data Structure DisassembleWindow
//    Purpose: Specialized OutputWindow displaying 6502 disassembly output with Clear and Save toolbar buttons
class DisassembleWindow : public OutputWindow
{
private:
	HWND FBtnClear;
	HWND FBtnSave;

protected:
	void OnCreateToolbar(HWND hwnd) override;
	void OnLayoutToolbar(int width, int dpi) override;
	void OnToolbarCommand(WORD id) override;

public:
	DisassembleWindow();
	~DisassembleWindow() override;
};
//---------------------------------------------------------------------------
extern DisassembleWindow *frmDisassemble;
//---------------------------------------------------------------------------
#endif
