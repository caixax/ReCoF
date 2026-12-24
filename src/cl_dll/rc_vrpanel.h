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
	RCVP_PADLOCK,
	RCVP_SLOTS,
};

struct RcVrPanel_t
{
	int		kind;					// RCVP_
	float	x, y, w, h;				// in the window, pixels from its top left corner
	float	width;					// how wide it is in the world, metres
	int		iOpaque;				// how it is drawn (rc_vr.cpp RcVrDrawScreen)
	int		iKeys;					// what stands by it to be pressed too, RCVK_
	float	keysW, keysH;			// its size, metres
};

// the panel that is open, RCVP_NONE for none; its backdrop, made to hide the rest of a flat screen, is put away
int		RcVrPanel_Find( RcVrPanel_t &panel );
// as its own cross or its "no"
void	RcVrPanel_Close( void );

// B647, B648: what stands by a panel: the keyboard under the computer, the dials of the padlock over its buttons. A place on
// it is from its bottom left corner, 0 to 1
enum { RCVK_NONE, RCVK_KEYBOARD, RCVK_DIALS };
#define RCVK_W		1152			// the keyboard's picture
#define RCVK_H		452
// the padlock's model (models/items/padlock.mdl): metres for one of its units, how far before its origin the dials' front
// is, and how far under it their middle and the model's bottom are
#define RCVK_PAD_UNIT	( 0.2f / 37.4f )
#define RCVK_PAD_FRONT	10.3f
#define RCVK_PAD_DIALS	13.5f
#define RCVK_PAD_BOTTOM	33.1f
// the key there, -1 for none, and the key's corners
int		RcVrKeys_At( int iKeys, float u, float v, float *rect );
void	RcVrKeys_Press( int key );
// the computer opened: the user name is ready to be typed
void	RcVrKeys_Open( void );
// the picture, RCVK_W by RCVK_H, bottom row first, blue green red alpha
bool	RcVrKeys_Picture( unsigned char *bits );

#endif // RC_VRPANEL_H
