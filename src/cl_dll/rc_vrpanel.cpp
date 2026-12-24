// ReCoF VR (B645): which of the game's object panels is open and where it is in the window (rc_vrpanel.h)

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
#include "rc_client.h"
#include "rc_vrpanel.h"

int RcVrPanel_Find( RcVrPanel_t &panel )
{
	panel.kind = RCVP_NONE;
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
#undef RC_OPEN
#undef RC_PANEL
	if ( !part )
		return panel.kind = RCVP_NONE;
	if ( back )
		back->setVisible( false );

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
	}
}
