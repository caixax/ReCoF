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
};

typedef float RcVrBones_t[ 128 ][ 3 ][ 4 ];

// once a frame: the model a hand holds (0 left, 1 right), NULL for none, and its animation; and the hands' own model
void	RcVrHands_Held( int h, studiohdr_t *hdr, const char *name, int seq );
void	RcVrHands_Model( studiohdr_t *hdr, const char *name );

// the hand holds something: its model has more than hands in it
bool	RcVrHands_Holds( int h );
// what is in the hand has hands of its own, which are not drawn
bool	RcVrHands_HasHands( int h );
// it is held by a handle, as an axe or a knife, not pointed as a gun
bool	RcVrHands_ByHandle( int h );
// the barrel over the grip: how far to the left and up of the hand it is, in units; palm as below
bool	RcVrHands_Muzzle( int h, float palm, float &left, float &up );

// a model's bones (already set up, in the game) moved into the hand; palm: a palm's length in units (wrist to
// knuckles), which sizes everything; scale: what the bones were scaled by, for the lighting
bool	RcVrHands_ItemBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, float palm, float &scale );
// one hand of the hands' model; bTwoHand: a free hand holds the gun of the other one
bool	RcVrHands_HandBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, bool bTwoHand, bool bArms, float palm, float &scale );

// a mesh of a weapon model that is a hand, a glove or a sleeve
bool	RcVrHands_IsHandMesh( studiohdr_t *hdr, const mstudiomodel_t *sub, const mstudiomesh_t *mesh, const char *texture );

#endif // RC_VRHANDS_H
