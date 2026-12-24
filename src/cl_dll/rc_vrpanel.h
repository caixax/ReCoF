// ReCoF VR (B645): the game's locks and other things that are used on a flat panel (keypads, the computer, the telephones,
// the fuse box, the statues, saving) as things in the world, small and within reach, pressed with a finger.
//
// The panels stay the game's own VGUI1 ones and are still drawn into the window; rc_vr.cpp cuts the panel out of the
// window's picture, puts it where the lock is, and turns a fingertip that goes through it into a mouse click.

#ifndef RC_VRPANEL_H
#define RC_VRPANEL_H

enum
{
	RCVP_NONE,
	RCVP_KEYPAD,
	RCVP_COMPUTER,
	RCVP_TELEPHONE,
	RCVP_PHONE,
	RCVP_FUSES,
	RCVP_STATUE,
	RCVP_SAVE,
	RCVP_YESNO,
};

struct RcVrPanel_t
{
	int		kind;					// RCVP_
	float	x, y, w, h;				// in the window, pixels from its top left corner
	float	width;					// how wide it is in the world, metres
	int		iOpaque;				// how it is drawn (rc_vr.cpp RcVrDrawScreen)
};

// the panel that is open, RCVP_NONE for none; its backdrop, made to hide the rest of a flat screen, is put away
int		RcVrPanel_Find( RcVrPanel_t &panel );
// as its own cross or its "no"
void	RcVrPanel_Close( void );

#endif // RC_VRPANEL_H
