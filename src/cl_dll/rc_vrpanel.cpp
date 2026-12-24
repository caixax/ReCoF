// ReCoF VR (B645): which of the game's object panels is open and where it is in the window (rc_vrpanel.h); B647: the
// computer's keyboard

#include <VGUI_App.h>
#include <VGUI_TextEntry.h>
#include <VGUI_TextPanel.h>

#include "hud.h"
#include "cl_util.h"
#include "vgui_TeamFortressViewport.h"
#include "Keypad_guess.h"
#include "Computer_guess.h"
#include "Telephone_guess.h"
#include "Phone_guess.h"
#include "PuzzleBar_guess.h"
#include "AnimalStatue_guess.h"
#include "Save_guess.h"
#include "Yesno_guess.h"
#include "SaveLoad_guess.h"
#include "Padlock_guess.h"
#include "rc_client.h"
#include "rc_vrpanel.h"

#include <windows.h>
#include <string.h>

int RcVrPanel_Find( RcVrPanel_t &panel )
{
	panel.kind = RCVP_NONE;
	panel.iKeys = RCVK_NONE;
	panel.keysW = panel.keysH = 0;
	if ( !gViewPort )
		return RCVP_NONE;

	vgui::Panel *part = NULL, *back = NULL;
#define RC_OPEN( p ) ( gViewPort->p && gViewPort->p->isVisible() )
#define RC_PANEL( k, p, b, w, o ) ( panel.kind = k, part = p, back = b, panel.width = w, panel.iOpaque = o )
	if ( RC_OPEN( m_pKeypad_guess ) )
		RC_PANEL( RCVP_KEYPAD, gViewPort->m_pKeypad_guess->m_pPanelBack_guess, gViewPort->m_pKeypad_guess->m_pBackground_guess, 0.36f, 1 );
	else if ( RC_OPEN( m_pComputer_guess ) )
		RC_PANEL( RCVP_COMPUTER, gViewPort->m_pComputer_guess->m_pScreen_guess, gViewPort->m_pComputer_guess->m_pBackground_guess, 0.42f, 1 );
	else if ( RC_OPEN( m_pTelephone_guess ) )
		RC_PANEL( RCVP_TELEPHONE, gViewPort->m_pTelephone_guess->m_pTelephone_guess, gViewPort->m_pTelephone_guess->m_pBackground_guess, 0.36f, 3 );
	else if ( RC_OPEN( m_pPhone_guess ) )
		RC_PANEL( RCVP_PHONE, gViewPort->m_pPhone_guess->m_pPhone_guess, gViewPort->m_pPhone_guess->m_pBackground_guess, 0.17f, 1 );
	else if ( RC_OPEN( m_pPuzzleBar_guess ) )
		RC_PANEL( RCVP_FUSES, gViewPort->m_pPuzzleBar_guess->m_pImagePanel_guess, NULL, 0.28f, 1 );
	else if ( RC_OPEN( m_pAnimalStatue_guess ) )
		RC_PANEL( RCVP_STATUE, gViewPort->m_pAnimalStatue_guess->m_pButtons_guess, gViewPort->m_pAnimalStatue_guess->m_pBackground_guess, 0.44f, 1 );
	else if ( RC_OPEN( m_pSave_guess ) )
		RC_PANEL( RCVP_SAVE, gViewPort->m_pSave_guess->m_pImagePanel_guess, NULL, 0.38f, 2 );
	else if ( RC_OPEN( m_pYesno_guess ) )
		RC_PANEL( RCVP_YESNO, gViewPort->m_pYesno_guess->m_pImagePanel_guess, NULL, 0.38f, 2 );
	else if ( RC_OPEN( m_pSaveLoad_guess ) )
		RC_PANEL( RCVP_SLOTS, gViewPort->m_pSaveLoad_guess->m_pBackground_guess, NULL, 0.46f, 1 );	// B649
	else if ( RC_OPEN( m_pPadlock_guess ) )
		RC_PANEL( RCVP_PADLOCK, gViewPort->m_pPadlock_guess->m_pButtons_guess, NULL, 0.2f, 3 );
#undef RC_OPEN
#undef RC_PANEL
	if ( !part )
		return panel.kind = RCVP_NONE;
	if ( back )
		back->setVisible( false );
	if ( panel.kind == RCVP_COMPUTER && !gViewPort->m_pComputer_guess->m_iLoggedOn_guess )
	{
		panel.iKeys = RCVK_KEYBOARD;
		panel.keysW = 0.46f;
		panel.keysH = panel.keysW * RCVK_H / RCVK_W;
	}
	else if ( panel.kind == RCVP_PADLOCK )
	{
		panel.iKeys = RCVK_DIALS;
		panel.keysW = 21 * RCVK_PAD_UNIT;
		panel.keysH = 17.6f * RCVK_PAD_UNIT;
	}

	int x, y, w, h;
	part->getBounds( x, y, w, h );
	float s, ax, ay;
	if ( !RcHudPanelScale( part, s, ax, ay ) )	// HUD size grows it from the middle
		s = 1, ax = ay = 0;
	panel.x = ax + ( x - ax ) * s;
	panel.y = ay + ( y - ay ) * s;
	panel.w = w * s;
	panel.h = h * s;
	return panel.kind;
}

void RcVrPanel_Close( void )
{
	RcVrPanel_t panel;
	switch ( RcVrPanel_Find( panel ) )
	{
	case RCVP_KEYPAD:		gViewPort->m_pKeypad_guess->ActionSignal( 1 ); break;
	case RCVP_COMPUTER:		gViewPort->m_pComputer_guess->ActionSignal( 2 ); break;
	case RCVP_TELEPHONE:	gViewPort->m_pTelephone_guess->ActionSignal( 12 ); break;
	case RCVP_FUSES:		gViewPort->m_pPuzzleBar_guess->ActionSignal( 5 ); break;
	case RCVP_STATUE:		gViewPort->m_pAnimalStatue_guess->ActionSignal( 1 ); break;
	case RCVP_SAVE:			gViewPort->m_pSave_guess->ActionSignal( 3 ); break;
	case RCVP_YESNO:		gViewPort->m_pYesno_guess->ActionSignal( 3 ); break;
	case RCVP_SLOTS:		gViewPort->m_pSaveLoad_guess->ActionSignal( 1 ); break;
	case RCVP_PADLOCK:		gViewPort->m_pPadlock_guess->ActionSignal( 5 ); break;
	}
}

// ------------------------------------------------------------------------------------------------------------
// B647: the keyboard

#define RCVK_CELL	100
#define RCVK_EDGE	26
enum { RCVK_BACK = 8, RCVK_TAB = 9, RCVK_ENTER = 13 };

static const struct { int col, row, wide; wchar_t label[ 6 ]; char ch; } s_rgKeys[] =
{
	{ 0, 0, 1, L"1", '1' }, { 1, 0, 1, L"2", '2' }, { 2, 0, 1, L"3", '3' }, { 3, 0, 1, L"4", '4' }, { 4, 0, 1, L"5", '5' },
	{ 5, 0, 1, L"6", '6' }, { 6, 0, 1, L"7", '7' }, { 7, 0, 1, L"8", '8' }, { 8, 0, 1, L"9", '9' }, { 9, 0, 1, L"0", '0' }, { 10, 0, 1, L"\x2190", RCVK_BACK },
	{ 0, 1, 1, L"Q", 'q' }, { 1, 1, 1, L"W", 'w' }, { 2, 1, 1, L"E", 'e' }, { 3, 1, 1, L"R", 'r' }, { 4, 1, 1, L"T", 't' },
	{ 5, 1, 1, L"Y", 'y' }, { 6, 1, 1, L"U", 'u' }, { 7, 1, 1, L"I", 'i' }, { 8, 1, 1, L"O", 'o' }, { 9, 1, 1, L"P", 'p' }, { 10, 1, 1, L".", '.' },
	{ 0, 2, 1, L"A", 'a' }, { 1, 2, 1, L"S", 's' }, { 2, 2, 1, L"D", 'd' }, { 3, 2, 1, L"F", 'f' }, { 4, 2, 1, L"G", 'g' },
	{ 5, 2, 1, L"H", 'h' }, { 6, 2, 1, L"J", 'j' }, { 7, 2, 1, L"K", 'k' }, { 8, 2, 1, L"L", 'l' }, { 9, 2, 2, L"Enter", RCVK_ENTER },
	{ 0, 3, 1, L"Z", 'z' }, { 1, 3, 1, L"X", 'x' }, { 2, 3, 1, L"C", 'c' }, { 3, 3, 1, L"V", 'v' }, { 4, 3, 1, L"B", 'b' },
	{ 5, 3, 1, L"N", 'n' }, { 6, 3, 1, L"M", 'm' }, { 7, 3, 1, L"-", '-' }, { 8, 3, 1, L"_", '_' }, { 9, 3, 2, L"Tab", RCVK_TAB },
};
#define RCVK_KEYS	( (int)( sizeof( s_rgKeys ) / sizeof( s_rgKeys[ 0 ] ) ) )

int RcVrKeys_At( int iKeys, float u, float v, float *rect )
{
	if ( iKeys == RCVK_DIALS )
	{
		// four, one over the other
		int k = (int)( ( 1 - v ) * 4 );
		if ( u < 0 || u > 1 || v < 0 || v > 1 || k > 3 )
			return -1;
		rect[ 0 ] = 0.2f;							// what the padlock's window shows of it
		rect[ 1 ] = 1 - ( k + 0.86f ) / 4;
		rect[ 2 ] = 0.8f;
		rect[ 3 ] = 1 - ( k + 0.14f ) / 4;
		return k;
	}
	float x = u * RCVK_W - RCVK_EDGE, y = ( 1 - v ) * RCVK_H - RCVK_EDGE;
	for ( int k = 0; k < RCVK_KEYS; k++ )
	{
		float x0 = (float)s_rgKeys[ k ].col * RCVK_CELL, y0 = (float)s_rgKeys[ k ].row * RCVK_CELL, x1 = x0 + s_rgKeys[ k ].wide * RCVK_CELL, y1 = y0 + RCVK_CELL;
		if ( x < x0 || x >= x1 || y < y0 || y >= y1 )
			continue;
		rect[ 0 ] = ( x0 + RCVK_EDGE + 4 ) / RCVK_W;
		rect[ 1 ] = 1 - ( y1 + RCVK_EDGE - 4 ) / RCVK_H;
		rect[ 2 ] = ( x1 + RCVK_EDGE - 4 ) / RCVK_W;
		rect[ 3 ] = 1 - ( y0 + RCVK_EDGE + 4 ) / RCVK_H;
		return k;
	}
	return -1;
}

// the game's own words in a field that nothing was typed in
static bool RcVrKeysPrompt( const char *text )
{
	return !strncmp( text, "Enter a ", 8 ) || !strncmp( text, "Invalid ", 8 );
}

void RcVrKeys_Open( void )
{
	gViewPort->m_pComputer_guess->m_pUser_guess->requestFocus();
}

void RcVrKeys_Press( int key )
{
	RcVrPanel_t panel;
	RcVrPanel_Find( panel );
	if ( panel.iKeys == RCVK_DIALS && key >= 0 )
		gViewPort->m_pPadlock_guess->ActionSignal( key + 1 );
	if ( key < 0 || key >= RCVK_KEYS || panel.iKeys != RCVK_KEYBOARD )
		return;
	CComputer *pc = gViewPort->m_pComputer_guess;
	const bool bPassword = pc->m_pPassword_guess->hasFocus();
	vgui::TextEntry *entry = bPassword ? pc->m_pPassword_guess : pc->m_pUser_guess;
	char text[ 256 ], other[ 256 ];
	entry->getText( 0, text, sizeof( text ) );
	pc->m_pPassword_guess->getText( 0, other, sizeof( other ) );
	switch ( s_rgKeys[ key ].ch )
	{
	case RCVK_ENTER:
		// after the user name the password, as at any computer
		if ( bPassword || ( other[ 0 ] && !RcVrKeysPrompt( other ) ) )
			pc->ActionSignal( 1 );
		else
			pc->m_pPassword_guess->requestFocus();
		return;
	case RCVK_TAB:
		( bPassword ? pc->m_pUser_guess : pc->m_pPassword_guess )->requestFocus();
		return;
	}
	if ( !bPassword )
		entry->requestFocus();
	if ( RcVrKeysPrompt( text ) )
	{
		entry->setText( "", 0 );
		text[ 0 ] = 0;
	}
	if ( s_rgKeys[ key ].ch == RCVK_BACK )
		entry->doBackspace();
	else if ( strlen( text ) < 32 )
		entry->doInsertChar( s_rgKeys[ key ].ch );
}

bool RcVrKeys_Picture( unsigned char *bits )
{
	BITMAPINFO bi;
	memset( &bi, 0, sizeof( bi ) );
	bi.bmiHeader.biSize = sizeof( bi.bmiHeader );
	bi.bmiHeader.biWidth = RCVK_W;
	bi.bmiHeader.biHeight = RCVK_H;
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	void *dib = NULL;
	HDC dc = CreateCompatibleDC( NULL );
	HBITMAP bmp = dc ? CreateDIBSection( dc, &bi, DIB_RGB_COLORS, &dib, NULL, 0 ) : NULL;
	if ( !bmp || !dib )
	{
		if ( dc )
			DeleteDC( dc );
		return false;
	}
	HGDIOBJ oldBmp = SelectObject( dc, bmp );
	HFONT big = CreateFontA( -46, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial" );
	HFONT small_ = CreateFontA( -36, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial" );
	HGDIOBJ oldFont = SelectObject( dc, big ), oldPen = SelectObject( dc, GetStockObject( NULL_PEN ) );
	SetBkMode( dc, TRANSPARENT );

	// an old beige one, as the monitor it belongs to
	RECT all = { 0, 0, RCVK_W, RCVK_H };
	HBRUSH plate = CreateSolidBrush( RGB( 128, 124, 110 ) ), side = CreateSolidBrush( RGB( 74, 71, 62 ) ), light = CreateSolidBrush( RGB( 178, 174, 158 ) ), top = CreateSolidBrush( RGB( 160, 156, 140 ) );
	FillRect( dc, &all, plate );
	HGDIOBJ oldBrush = SelectObject( dc, side );
	for ( int k = 0; k < RCVK_KEYS; k++ )
	{
		int x0 = RCVK_EDGE + s_rgKeys[ k ].col * RCVK_CELL, y0 = RCVK_EDGE + s_rgKeys[ k ].row * RCVK_CELL, x1 = x0 + s_rgKeys[ k ].wide * RCVK_CELL, y1 = y0 + RCVK_CELL;
		SelectObject( dc, side );
		RoundRect( dc, x0 + 3, y0 + 3, x1 - 2, y1 - 2, 18, 18 );
		SelectObject( dc, light );
		RoundRect( dc, x0 + 8, y0 + 5, x1 - 7, y1 - 13, 16, 16 );
		SelectObject( dc, top );
		RoundRect( dc, x0 + 11, y0 + 8, x1 - 10, y1 - 16, 14, 14 );
		RECT rc = { x0, y0 - 4, x1, y1 - 8 };
		SelectObject( dc, s_rgKeys[ k ].wide > 1 ? small_ : big );
		SetTextColor( dc, RGB( 28, 26, 22 ) );
		DrawTextW( dc, s_rgKeys[ k ].label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX );
	}
	GdiFlush();
	memcpy( bits, dib, RCVK_W * RCVK_H * 4 );
	for ( int i = 3; i < RCVK_W * RCVK_H * 4; i += 4 )
		bits[ i ] = 255;

	SelectObject( dc, oldBrush );
	SelectObject( dc, oldPen );
	SelectObject( dc, oldFont );
	SelectObject( dc, oldBmp );
	DeleteObject( plate );
	DeleteObject( side );
	DeleteObject( light );
	DeleteObject( top );
	DeleteObject( big );
	DeleteObject( small_ );
	DeleteObject( bmp );
	DeleteDC( dc );
	return true;
}
