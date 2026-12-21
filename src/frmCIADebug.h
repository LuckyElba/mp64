//---------------------------------------------------------------------------

#ifndef frmCIADebugH
#define frmCIADebugH
//---------------------------------------------------------------------------
#include "OutputForm.h"
//---------------------------------------------------------------------------
class CiaDebugWindow : public OutputWindow
{
private:
	HWND FBtnClear;

protected:
	LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) override;
	void OnCreateToolbar(HWND hwnd) override;
	void OnLayoutToolbar(int width, int dpi) override;
	void OnToolbarCommand(WORD id) override;

public:
	CiaDebugWindow();
	~CiaDebugWindow() override;
};
//---------------------------------------------------------------------------
extern CiaDebugWindow *frmDebug;
//---------------------------------------------------------------------------
#endif
