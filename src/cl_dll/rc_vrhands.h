// ReCoF VR (B636): hands of their own and weapons of their own in a headset (rc_vr.cpp).
//
// Every weapon model of Cry of Fear is made for the flat screen: Simon's two hands and arms are part of it and carry
// it through each animation. In a headset those hands cannot be the player's: here each model is drawn as the weapon
// alone (its hand meshes are left out), held still at the grip while its slide, its magazine or its blade still move,
// and both hands are always the same ones, from models/weapons/v_actions.mdl, closed round what they hold the way the
// weapon's own animator closed them. Nothing of the game's models is copied: it all happens as they are drawn.
//
// This file knows models and matrices only, no OpenVR and no engine calls.

#ifndef RC_VRHANDS_H
#define RC_VRHANDS_H

struct RcVrHandPose_t
{
	bool	valid;
	float	pos[ 3 ];						// where the hand grips the controller, in the game
	float	fwd[ 3 ], right[ 3 ], up[ 3 ];	// the aim's axes
	float	handle;							// degrees from the aim up to the controller's handle
	float	trigger, grip, thumb;			// the fingers: 0 open, 1 closed
	bool	bPoint;							// B645: what it holds is put away and its first finger points
};

typedef float RcVrBones_t[ 128 ][ 3 ][ 4 ];

// once a frame: the model a hand holds (0 left, 1 right), NULL for none, and its animation; and the hands' own model
void	RcVrHands_Held( int h, studiohdr_t *hdr, const char *name, int seq );
// its model's file name, "" for none
const char *RcVrHands_Name( int h );
void	RcVrHands_Model( studiohdr_t *hdr, const char *name );

// the hand holds something: its model has more than hands in it
bool	RcVrHands_Holds( int h );
// what is in the hand has hands of its own, which are not drawn
bool	RcVrHands_HasHands( int h );
// it is held by a handle, as an axe or a knife, not pointed as a gun
bool	RcVrHands_ByHandle( int h );
// the barrel over the grip: how far to the left and up of the hand it is, in units; palm as below
bool	RcVrHands_Muzzle( int h, float palm, float &left, float &up );

// how a gun is loaded by hand
enum
{
	RCVG_MAG,		// B640: a magazine, and a slide after an empty one
	RCVG_TUBE,		// B641: shell by shell, and a pump after each shot (the shotgun)
	RCVG_CYLINDER,	// round by round with the cylinder out (the revolver)
	RCVG_BOLT,		// round by round with the bolt open, and the bolt after each shot (the rifle)
};

// B640: a gun that is loaded by hand; NULL for every other weapon and for models of someone's own whose bones have other
// names. Its measures are in centimetres from the grip, forward, left and up
struct RcVrMagGun_t
{
	const char	*name, *mag, *mag2, *slide;	// in the model's file name; its bones (and theirs)
	int			id;							// the weapon's
	int			clip;
	float		travel;						// how far the slide or the charging handle comes back
	bool		bLocks;						// its slide stays back when it is empty, by the animation
	const char	*out, *in, *back, *forward;	// sounds, in weapons/
	const char	*floor;						// the magazine on the floor, or its empty case, in models/
	int			kind;						// RCVG_
	const char	*slide2;					// another bone that goes with the slide, or NULL
	const char	*work;						// the animation that works the pump, the bolt or the cylinder: closed at the
	int			from, to;					// first of these frames, open at the last
	const char	*shell;						// and one that has the loose shell (mag) turned as it goes in, or NULL
	int			shellAt;
	float		load[ 3 ];					// where the rounds go in
	float		hold[ 3 ];					// where a hand holds the magazine, as it sits in the gun
	float		magLo[ 3 ], magHi[ 3 ], slideLo[ 3 ], slideHi[ 3 ];
};
const RcVrMagGun_t	*RcVrHands_MagGun( int h );

enum
{
	RCVM_IN,		// in the gun, or drop centimetres out of it
	RCVM_GONE,
	RCVM_HAND,		// in the other hand
	RCVM_ANIM,		// the weapon's own animation moves everything
};
// how the gun in hand h is drawn: its magazine (or a round), and its slide, pump or bolt pull centimetres back; a
// cylinder is out at travel. rounds and cases are how many are in it to be seen
void	RcVrHands_Mag( int h, int iWhere, float drop, float pull, int rounds, int cases );
// a place in the game as the gun has it: centimetres from the grip, forward, left and up
void	RcVrHands_InGun( int h, const RcVrHandPose_t &pose, float palm, const float *point, float *cm );
// the same the other way round
void	RcVrHands_FromGun( int h, const RcVrHandPose_t &pose, float palm, const float *cm, float *point );

// a model's bones (already set up, in the game) moved into the hand; palm: a palm's length in units (wrist to
// knuckles), which sizes everything; scale: what the bones were scaled by, for the lighting
bool	RcVrHands_ItemBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, float palm, float &scale );
// one hand of the hands' model; bTwoHand: a free hand holds the gun of the other one
bool	RcVrHands_HandBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, bool bTwoHand, bool bArms, float palm, float &scale );

// B645: where the end of its first finger was drawn, in the game; false when the hand was not drawn yet
bool	RcVrHands_Tip( int h, float *tip );

// a mesh of a weapon model that is a hand, a glove or a sleeve
bool	RcVrHands_IsHandMesh( studiohdr_t *hdr, const mstudiomodel_t *sub, const mstudiomesh_t *mesh, const char *texture );

#endif // RC_VRHANDS_H
