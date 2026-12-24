// ReCoF VR: Cry of Fear in a headset through OpenVR (SteamVR), only with the -vr launch option (rc_vr.h)
//
// Spaces: OpenVR's tracking space is in metres, +X right, +Y up, -Z forward. The game's is in units, +X forward,
// +Y left, +Z up. RcVrToGame turns a tracking direction into a game one; the turn yaw (snap turns, the server's
// own turns of the player) and the world scale (rc_vr_scale units a metre) are applied on top. The head's
// offset from where it was at the last recentre moves the eyes away from the game's eye position (clamped), so
// the player can lean and look around a corner while the game keeps the body where the movement put it.
//
// A frame: CL_CreateMove reads the controllers (movement, snap turn, buttons, the aim the server shoots along);
// V_CalcRefdef runs the game's view once, then asks the engine for four passes (left eye, its head shield
// pass, right eye, its head shield pass), each into the eye's framebuffer with the wrapper (opengl32.dll)
// setting the eye's projection and viewport; HUD_Redraw puts the window back for the 2D; at the swap the 2D is
// copied into a texture and drawn on a screen in front of the player in both eyes, with the laser pointer, both
// eyes go to SteamVR, the left eye and the 2D go to the window, and WaitGetPoses waits for the next frame's
// poses.

// OpenVR first: its standard headers must come before the SDK's macros
#include "../external/openvr/headers/openvr.h"

#include "hud.h"
#include "cl_util.h"
#include "cvardef.h"
#include "const.h"
#include "pm_defs.h"
#include "pmtrace.h"
#include "ref_params.h"
#include "usercmd.h"
#include "com_model.h"
#include "studio.h"
#include "entity_types.h"
#include "r_studioint.h"
#include "screenfade.h"
#include "shake.h"
#include "rc_client.h"
#include "rc_glsl.h"
#include "log.h"
#include "rc_vr.h"
#include "rc_vrhands.h"
#include "rc_vrpanel.h"
#include "vgui_TeamFortressViewport.h"
#include "HUDControl_guess.h"
#include "ammo.h"
#include "ammohistory.h"
#include "r_efx.h"
#include "event_api.h"
#include "parsemsg.h"

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>


// ------------------------------------------------------------------------------------------------------------
// GL pieces the client does not load (glmanager.cpp)

#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER					0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER					0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0			0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT				0x8D00
#endif
#ifndef GL_STENCIL_ATTACHMENT
#define GL_STENCIL_ATTACHMENT			0x8D20
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8				0x88F0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE			0x8CD5
#endif
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING			0x8CA6
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM				0x8B8D
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE				0x84E0
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0						0x84C0
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER				0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER				0x8CA9
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES					0x8D57
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE				0x812F
#endif

typedef void	( APIENTRY *RcGlGenFramebuffers_t )( GLsizei, GLuint * );
typedef void	( APIENTRY *RcGlBindFramebuffer_t )( GLenum, GLuint );
typedef void	( APIENTRY *RcGlFramebufferTexture2D_t )( GLenum, GLenum, GLenum, GLuint, GLint );
typedef void	( APIENTRY *RcGlGenRenderbuffers_t )( GLsizei, GLuint * );
typedef void	( APIENTRY *RcGlBindRenderbuffer_t )( GLenum, GLuint );
typedef void	( APIENTRY *RcGlRenderbufferStorage_t )( GLenum, GLenum, GLsizei, GLsizei );
typedef void	( APIENTRY *RcGlFramebufferRenderbuffer_t )( GLenum, GLenum, GLenum, GLuint );
typedef GLenum	( APIENTRY *RcGlCheckFramebufferStatus_t )( GLenum );
typedef void	( APIENTRY *RcGlRenderbufferStorageMultisample_t )( GLenum, GLsizei, GLenum, GLsizei, GLsizei );
typedef void	( APIENTRY *RcGlBlitFramebuffer_t )( GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum );
typedef void	( APIENTRY *RcGlLineWidth_t )( GLfloat );
typedef void	( APIENTRY *RcGlPointSize_t )( GLfloat );
typedef void	( APIENTRY *RcGlActiveTexture_t )( GLenum );
typedef BOOL	( WINAPI *RcWglSwapInterval_t )( int );

static struct
{
	RcGlGenFramebuffers_t			GenFramebuffers;
	RcGlBindFramebuffer_t			BindFramebuffer;
	RcGlFramebufferTexture2D_t		FramebufferTexture2D;
	RcGlGenRenderbuffers_t			GenRenderbuffers;
	RcGlBindRenderbuffer_t			BindRenderbuffer;
	RcGlRenderbufferStorage_t		RenderbufferStorage;
	RcGlFramebufferRenderbuffer_t	FramebufferRenderbuffer;
	RcGlCheckFramebufferStatus_t	CheckFramebufferStatus;
	RcGlRenderbufferStorageMultisample_t	RenderbufferStorageMultisample;
	RcGlBlitFramebuffer_t			BlitFramebuffer;
	RcGlLineWidth_t					LineWidth;
	RcGlPointSize_t					PointSize;
	RcGlActiveTexture_t				ActiveTexture;
} s_gl;

// opengl32.dll (src/opengl32/opengl32.cpp): the eye's projection and viewport, and the swap callback
typedef void ( __stdcall *RcVrSetEye_t )( int active, float l, float r, float b, float t, int eyeW, int eyeH, int winW, int winH );
typedef void ( __stdcall *RcVrSetSwapHook_t )( void ( __stdcall *pfn )( HDC ) );
static RcVrSetEye_t			s_pfnSetEye;

// ------------------------------------------------------------------------------------------------------------
// OpenVR

typedef uint32_t	( *RcVR_InitInternal2_t )( vr::EVRInitError *peError, vr::EVRApplicationType eType, const char *pStartupInfo );
typedef void		( *RcVR_ShutdownInternal_t )( void );
typedef void *		( *RcVR_GetGenericInterface_t )( const char *pchVersion, vr::EVRInitError *peError );
typedef const char *( *RcVR_GetErrorText_t )( vr::EVRInitError eError );

static HMODULE						s_hOpenVR;
static RcVR_ShutdownInternal_t		s_pfnShutdown;
static vr::IVRSystem				*s_pSystem;
static vr::IVRCompositor			*s_pComp;
static vr::IVRRenderModels			*s_pModels;			// B636: where the hand holds each kind of controller; may be NULL
static bool							s_bActive;

static vr::TrackedDevicePose_t		s_rgPoses[ vr::k_unMaxTrackedDeviceCount ];
static bool							s_bPoses;

static uint32_t		s_iEyeW, s_iEyeH;					// eye framebuffer size
static float		s_rgTan[ 2 ][ 4 ];					// each eye's left, right, bottom, top tangents (GL sense)
static vr::HmdMatrix34_t s_rgEyeToHead[ 2 ];

static GLuint		s_rgFbo[ 2 ], s_rgEyeTex[ 2 ], s_rgDepth[ 2 ];
static GLuint		s_rgMsFbo[ 2 ], s_rgMsColor[ 2 ], s_rgMsDepth[ 2 ];	// multisampled eyes (rc_vr_msaa), resolved into the above
static int			s_iSamples;
static bool			s_bResolved;						// the eyes were resolved this frame
static GLuint		s_texScreen;						// the window's 2D, copied at the swap
static int			s_iScreenW, s_iScreenH;
static GLuint		s_iProgram;							// the 2D's alpha from its brightness
static int			s_iProgTex, s_iProgOpaque, s_iProgFade;
static int			s_iGLState;							// 0 not made, 1 ready, -1 failed
static HWND			s_hWnd;

// the frame
static int			s_iPass;							// the pass V_CalcRefdef is in (0 to 3)
static bool			s_bShield;							// this frame has head shield passes
static bool			s_bSecondEye;
static bool			s_bEyesDrawn;						// the eyes were drawn this frame (a level is on)
static bool			s_bEyeBound;						// an eye framebuffer is bound
static int			s_iBoundEye;						// which one
static bool			s_bFlatPass;						// B633: GameUI is up on the VR menu's map: a last pass gives it the window
static bool			s_bNullPass;						// B633: in that pass

// tracking and the game
static float		s_flTurnYaw;						// game yaw of the tracking space's -Z
static float		s_rgRef[ 3 ];						// tracking position of the head at the last recentre
static bool			s_bRecentre = true;
static float		s_rgHeadGame[ 3 ];					// the head centre in the game this frame
static float		s_flBaseYaw;						// the yaw the tracking space is turned by this frame
static float		s_rgGameEye[ 3 ];					// where the game puts the eye (before the head offset)
static bool			s_bOwnView = true;
static bool			s_bPhysCrouch;						// the player crouches because the head went down
static float		s_flFeetZ;							// the floor under the player while crouching for real
static int			s_iWaterLevel;						// the view's water level (2 or more: the head is under)
static float		s_flCamHmdYaw;						// the head's yaw when a camera began
static bool			s_bWasCamera;
static float		s_flSmoothZ;
static float		s_rgLastSetAngles[ 3 ];
static bool			s_bAnglesSet;
static float		s_rgBodyOrg[ 2 ];					// B635: where the body was in the last view
static bool			s_bBodyOrg;
static bool			s_bFollow;							// B635: the body walks to where the head is
static float		s_flFollowShare;					// how much of the body's movement is that walk (the rest is the stick's)
static float		s_flFollowUntil;					// it still slides to a stop for a moment

// the hands
struct RcVrHand_t
{
	vr::TrackedDeviceIndex_t	index;
	bool						valid;
	float						pos[ 3 ];				// game position
	float						fwd[ 3 ], right[ 3 ], up[ 3 ];	// game axes after the aim pitch
	float						angles[ 3 ];			// view style angles (pitch down positive)
	float						tpos[ 3 ];				// tracking position
	float						tfwd[ 3 ], tup[ 3 ];	// tracking forward and up after the aim pitch
	vr::VRControllerState_t		state, old;
	vr::TrackedDeviceIndex_t	gripIndex;				// B636: the controller gripAt is of, plus 1
	int							gripTries;
	float						gripAt[ 3 ];			// where the palm holds it, in its own axes, metres
	float						trigger, grip, thumb;	// how closed the fingers are, 0 to 1
};
static RcVrHand_t	s_rgHand[ 2 ];						// 0 left, 1 right
static int			s_iGun = 1;							// B638: the hand that has the weapon; the other one is free or has the second item
static int			s_iAim = 1;							// B642: the hand that aims: of two weapons, the one whose trigger was pulled last
static char			s_rgszHad[ 2 ][ 64 ];				// what each hand had, to keep it there
static int			s_iTake;							// the hand that takes something new, until s_flTake
static int			s_iNextHand = 1;					// the controller with the next weapon's button: of two weapons it lets go of its own
static float		s_flTake;
static bool			s_rgbPairOut[ 2 ];					// the magazine is out of this one of two pistols
static int			s_rgZone[ 2 ];						// the holster each hand is in, with a weapon in it or not
static int			s_rgLastZone[ 2 ];					// the holster each hand is in (RcVrHolster)
static bool			s_rgbGripped[ 2 ];					// B639, rc_vr_holdgrip: the hand's grip holds what it has, and lets it go
static float		s_rgflGripTime[ 2 ];				// seconds the grip has been down
static float		s_flNextHeld;						// seconds the next weapon's button has been down
static float		s_rgThrow[ 2 ][ 3 ];				// the hand's fastest movement of the last tenth of a second, game units a second
static bool			s_bPassNear;						// the free hand's grip was closed at the weapon's (RcVrPassWeapon)
// B640: reloading by hand. What hl.dll says of the gun in the hand (rc_vrweapon.cpp), and what the free hand does with it
static int			s_iMagGun, s_iMag, s_iMagReserve;	// its id; 0 the magazine is in, 1 out, 2 in and the slide to be drawn; rounds
static bool			s_bMagWorks;						// B641: hl.dll waits for the pump or the bolt after each shot
static int			s_iCases;							// the revolver's rounds and empty cases
static bool			s_bRoundGrip;						// this press of the free hand's grip has brought rounds: it does not hold the gun
static float		s_flPumpFrom, s_flOpen, s_flWork, s_flNextRound;	// the free hand along the gun with the pump forward; the cylinder; the reload button's own pumping
static int			s_iMagHand;							// a magazine in the free hand: 1 the gun's own, 2 a new one
static bool			s_bMagGrab, s_bMagFront, s_bMagAway, s_bSlideGrab, s_bSlideBack;
static float		s_rgGrabAt[ 3 ], s_flMagDrop, s_flPull;
static bool			s_rgbGripTaken[ 2 ];				// this press of the grip took something: it is no button until it is let go
static float		s_flMotion;							// 0 to 1: how much the stick moves or turns the player (vignette)
static bool			s_bTwoHand;
static bool			s_bHandShots;						// the gun's offset went to the server this frame
static float		s_rgHandOffset[ 3 ];				// the gun (right hand) from the eye, game units							// the left hand steadies the gun
static float		s_rgAimPoint[ 3 ];					// where the right hand points in the game
static bool			s_bAimPoint;

// the 2D screen and the pointer
static float		s_rgScreenPose[ 3 ][ 4 ];			// tracking transform of the screen (menus)
static bool			s_bScreenPlaced;
static bool			s_bPointerOnScreen;
static float		s_flPointerU, s_flPointerV;
static float		s_rgPointerHit[ 3 ];
static bool			s_bCursorMode;

// B645: a lock or another thing the game shows on a flat panel, small in the world (rc_vrpanel.cpp)
static RcVrPanel_t	s_Object;							// kind RCVP_NONE: none is open
static float		s_rgObjectPose[ 3 ][ 4 ];			// as s_rgScreenPose
static bool			s_bFinger;							// a finger is near it: the pointer is under it, not the laser's
static bool			s_bFingerDown;						// and it presses
static int			s_iObjectWas;						// the one the pose is for
static float		s_rgKeysPose[ 3 ][ 4 ];				// B647: the keyboard under it
static GLuint		s_texKeys;
static int			s_iKey = -1;						// the key the pointer is on, and its corners
static float		s_rgKeyAt[ 4 ];
static float		s_flKeyLit;							// it was pressed: lit until then
static float		s_rgTipAt[ 2 ][ 3 ];				// the fingertips: along it and up it from its bottom left corner, and before it, metres

// B637: what the controllers' buttons do: each control has an archived cvar, rc_vr_bind_<id>, with an action's id
enum
{
	RCVC_LT, RCVC_LG, RCVC_X, RCVC_Y, RCVC_LS, RCVC_RT, RCVC_RG, RCVC_A, RCVC_B, RCVC_RS, RCVC_RU, RCVC_RD, RCVC_COUNT
};
static const struct { const char *id, *action, *name; } s_rgControls[ RCVC_COUNT ] =
{
	{ "lt", "attack2",		"LEFT TRIGGER" },
	{ "lg", "dodge",		"LEFT GRIP" },
	{ "x",  "inventory",	"X" },
	{ "y",  "menu",			"Y" },
	{ "ls", "sprint",		"LEFT STICK CLICK" },
	{ "rt", "attack",		"RIGHT TRIGGER" },
	{ "rg", "use",			"RIGHT GRIP" },
	{ "a",  "reload",		"A" },
	{ "b",  "nextslot",		"B" },
	{ "rs", "toggle",		"RIGHT STICK CLICK" },
	{ "ru", "jump",			"RIGHT STICK UP" },
	{ "rd", "duck",			"RIGHT STICK DOWN" },
};
static cvar_t		*s_rgpBind[ RCVC_COUNT ];
static bool			s_rgCtlDown[ RCVC_COUNT ];

// the actions: a command with a + is held with its control, the others run once a press
enum
{
	RCVB_ATTACK, RCVB_ATTACK2, RCVB_ATTACK3, RCVB_USE, RCVB_RELOAD, RCVB_JUMP, RCVB_DUCK, RCVB_SPRINT, RCVB_DODGE,
	RCVB_INVENTORY, RCVB_OBJECTIVES, RCVB_TOGGLE, RCVB_NEXTSLOT, RCVB_SLOT1, RCVB_SLOT2, RCVB_SLOT3, RCVB_FLASHLIGHT, RCVB_MENU, RCVB_NONE,
	RCVB_COUNT
};
static const struct { const char *id, *title, *cmd; } s_rgActions[ RCVB_COUNT ] =
{
	{ "attack",		"Fire",						"+attack" },
	{ "attack2",	"Aim, second attack",		"+attack2" },
	{ "attack3",	"Third attack",				"+attack3" },
	{ "use",		"Use, pick up",				"+use" },
	{ "reload",		"Reload",					"+reload" },
	{ "jump",		"Jump",						"+jump" },
	{ "duck",		"Crouch",					"+duck" },
	{ "sprint",		"Sprint",					"+sprint" },
	{ "dodge",		"Dodge",					"+dodge" },
	{ "inventory",	"Inventory",				"+inventory" },
	{ "objectives",	"Current objective",		"+objectives" },
	{ "toggle",		"Weapon's other function",	"weapontoggle" },
	{ "nextslot",	"Next quick slot",			"" },
	{ "slot1",		"Quick slot 1",				"quicksel 1" },
	{ "slot2",		"Quick slot 2",				"quicksel 2" },
	{ "slot3",		"Quick slot 3",				"quicksel 3" },
	{ "flashlight",	"Flashlight in co-op",		"flashlight" },
	{ "menu",		"This menu",				"" },
	{ "none",		"Nothing",					"" },
};
static bool			s_rgButtonDown[ RCVB_COUNT ];
static bool			s_bTurnLatch;
static bool			s_bMouseDown;
static int			s_iQuickSlot;
static float		s_flBothGrips;

static cvar_t *rc_vr_scale, *rc_vr_snapturn, *rc_vr_turnspeed, *rc_vr_aimpitch, *rc_vr_hand_fwd, *rc_vr_hand_right,
	*rc_vr_hand_up, *rc_vr_hidearms, *rc_vr_hud_dist, *rc_vr_hud_width, *rc_vr_menu_dist, *rc_vr_menu_width,
	*rc_vr_movehand, *rc_vr_lean, *rc_vr_renderscale, *rc_vr_mirror, *rc_vr_lefthand, *rc_vr_hints, *rc_vr_swing, *rc_vr_holsters, *rc_vr_hip_drop, *rc_vr_physcrouch, *rc_vr_twohand, *rc_vr_msaa, *rc_vr_vignette, *rc_vr_handshots, *rc_vr_handscale, *rc_vr_roomscale, *rc_vr_mainhand, *rc_vr_holdgrip, *rc_vr_reload, *rc_vr_pump, *rc_vr_debug;

extern int g_DrawHeadShied;						// view.cpp
extern vec3_t v_origin, v_angles;				// view.cpp
extern int g_iHeadShieldType_guess;				// StudioModelRenderer.cpp
extern cl_entity_t g_HeadShieldEnt;
int RcIN_InventoryOpen( void );					// input.cpp
int RcIN_MouseFree( void );						// inputw32.cpp: the menus or a panel have the mouse

// ------------------------------------------------------------------------------------------------------------
// maths

#define RCVR_PI 3.14159265358979f

static void RcVrToGame( const float *t, float *g )
{
	float x = -t[ 2 ], y = -t[ 0 ], z = t[ 1 ];
	g[ 0 ] = x; g[ 1 ] = y; g[ 2 ] = z;
}

static void RcVrToTracking( const float *g, float *t )
{
	float x = -g[ 1 ], y = g[ 2 ], z = -g[ 0 ];
	t[ 0 ] = x; t[ 1 ] = y; t[ 2 ] = z;
}

static void RcVrRotZ( float *v, float yaw )
{
	float s = sinf( yaw * RCVR_PI / 180 ), c = cosf( yaw * RCVR_PI / 180 );
	float x = v[ 0 ] * c - v[ 1 ] * s, y = v[ 0 ] * s + v[ 1 ] * c;
	v[ 0 ] = x; v[ 1 ] = y;
}

// tracking direction to game direction, with the turn
static void RcVrDirToGame( const float *t, float *g, float yaw )
{
	RcVrToGame( t, g );
	RcVrRotZ( g, yaw );
}

static void RcVrDirToTracking( const float *g, float *t, float yaw )
{
	float v[ 3 ] = { g[ 0 ], g[ 1 ], g[ 2 ] };
	RcVrRotZ( v, -yaw );
	RcVrToTracking( v, t );
}

// view style angles (pitch down positive, as cl_viewangles) from game axes; right points right
static void RcVrAngles( const float *f, const float *r, const float *u, float *angles )
{
	float sp = -f[ 2 ];
	if ( sp > 1 ) sp = 1;
	if ( sp < -1 ) sp = -1;
	angles[ 0 ] = asinf( sp ) * 180 / RCVR_PI;
	angles[ 1 ] = atan2f( f[ 1 ], f[ 0 ] ) * 180 / RCVR_PI;
	angles[ 2 ] = atan2f( -r[ 2 ], u[ 2 ] ) * 180 / RCVR_PI;
}

static void RcVrColumn( const vr::HmdMatrix34_t &m, int c, float *v )
{
	v[ 0 ] = m.m[ 0 ][ c ]; v[ 1 ] = m.m[ 1 ][ c ]; v[ 2 ] = m.m[ 2 ][ c ];
}

// a = b * c for 3x4 rigid transforms
static void RcVrMul34( const vr::HmdMatrix34_t &b, const vr::HmdMatrix34_t &c, vr::HmdMatrix34_t &a )
{
	vr::HmdMatrix34_t o;
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 4; j++ )
		{
			o.m[ i ][ j ] = b.m[ i ][ 0 ] * c.m[ 0 ][ j ] + b.m[ i ][ 1 ] * c.m[ 1 ][ j ] + b.m[ i ][ 2 ] * c.m[ 2 ][ j ];
			if ( j == 3 )
				o.m[ i ][ j ] += b.m[ i ][ 3 ];
		}
	}
	a = o;
}

// GL column-major view matrix (the inverse of a rigid tracking transform)
static void RcVrViewMatrix( const vr::HmdMatrix34_t &m, float *gl )
{
	// inverse rotation is the transpose; inverse translation is -R^T t
	for ( int c = 0; c < 3; c++ )
	{
		for ( int r = 0; r < 3; r++ )
			gl[ c * 4 + r ] = m.m[ c ][ r ];
		gl[ c * 4 + 3 ] = 0;
	}
	for ( int r = 0; r < 3; r++ )
		gl[ 12 + r ] = -( m.m[ 0 ][ r ] * m.m[ 0 ][ 3 ] + m.m[ 1 ][ r ] * m.m[ 1 ][ 3 ] + m.m[ 2 ][ r ] * m.m[ 2 ][ 3 ] );
	gl[ 15 ] = 1;
}

static float RcVrHmdYaw( void )
{
	// the yaw of the head's forward in the tracking space, game sense (counter-clockwise from -Z)
	const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float f[ 3 ] = { -m.m[ 0 ][ 2 ], -m.m[ 1 ][ 2 ], -m.m[ 2 ][ 2 ] };
	float g[ 3 ];
	RcVrToGame( f, g );
	return atan2f( g[ 1 ], g[ 0 ] ) * 180 / RCVR_PI;
}

static bool RcVrHmdValid( void )
{
	return s_bPoses && s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].bPoseIsValid;
}

// B635: the world turns round the player's head. Changing the yaw alone turned it round the place of the last
// recentre: with the head a step away from there, each turn swung the player sideways round it
static void RcVrTurn( float d )
{
	float old = s_flTurnYaw;
	s_flTurnYaw += d;
	if ( !RcVrHmdValid() )
		return;
	const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float off[ 3 ] = { m.m[ 0 ][ 3 ] - s_rgRef[ 0 ], 0, m.m[ 2 ][ 3 ] - s_rgRef[ 2 ] };
	float g[ 3 ];
	RcVrDirToGame( off, g, old );
	RcVrDirToTracking( g, off, s_flTurnYaw );
	s_rgRef[ 0 ] = m.m[ 0 ][ 3 ] - off[ 0 ];
	s_rgRef[ 2 ] = m.m[ 2 ][ 3 ] - off[ 2 ];
}

// B635: the body was moved by d (game units, level) to where the head is: the head's offset from it is that much less
static void RcVrShiftRef( const float *d )
{
	float g[ 3 ] = { d[ 0 ], d[ 1 ], 0 }, t[ 3 ];
	RcVrDirToTracking( g, t, s_flTurnYaw );
	s_rgRef[ 0 ] += t[ 0 ] / rc_vr_scale->value;
	s_rgRef[ 2 ] += t[ 2 ] / rc_vr_scale->value;
}

// ------------------------------------------------------------------------------------------------------------
// start

static void RcVrRecentre_f( void )
{
	s_bRecentre = true;
}

// B642: a weapon in each hand. The main one is the view model, which is the game's right one and its second attack
static bool RcVrPair( void )
{
	return RcVrHands_Holds( 0 ) && RcVrHands_Holds( 1 );
}

static int RcVrPairRounds( int h )
{
	return h == s_iGun ? gHUD.m_Ammo.m_iDualAmmoRight_guess : gHUD.m_Ammo.m_iDualAmmoLeft_guess;
}

static int RcVrDropHand( void )
{
	return RcVrPair() ? s_iNextHand : s_iGun;
}

// a weapon stays in the hand it was in when the other hand's comes or goes, and a new one comes into the hand that took it
static void RcVrKeepHands( const char *main, const char *second )
{
	static char s_szMain[ 64 ], s_szSecond[ 64 ];
	static float s_rgflEmpty[ 2 ];
	float now = gEngfuncs.GetClientTime();
	const bool bTake = s_flTake > now && s_flTake < now + 3;
	if ( strcmp( main, s_szMain ) || strcmp( second, s_szSecond ) )
	{
		int rgScore[ 2 ] = { 0, 0 };
		for ( int g = 0; g < 2; g++ )
		{
			const char *rgWhat[ 2 ] = { g ? second : main, g ? main : second };	// with the main one in hand g
			for ( int h = 0; h < 2; h++ )
			{
				if ( !rgWhat[ h ][ 0 ] )
					continue;
				if ( !strcmp( rgWhat[ h ], s_rgszHad[ h ] ) )
					rgScore[ g ] += 2;
				else if ( bTake && h == s_iTake )
					rgScore[ g ] += 1;
			}
		}
		if ( rgScore[ !s_iGun ] > rgScore[ s_iGun ] )
			s_iGun = !s_iGun;
		strncpy( s_szMain, main, sizeof( s_szMain ) - 1 );
		strncpy( s_szSecond, second, sizeof( s_szSecond ) - 1 );
		if ( main[ 0 ] )
			strcpy( s_rgszHad[ s_iGun ], s_szMain );
		if ( second[ 0 ] )
			strcpy( s_rgszHad[ !s_iGun ], s_szSecond );
	}
	// between two weapons the hands are empty for a moment
	for ( int h = 0; h < 2; h++ )
	{
		if ( ( h == s_iGun ? main : second )[ 0 ] || now < s_rgflEmpty[ h ] - 3 )
			s_rgflEmpty[ h ] = now;
		else if ( now > s_rgflEmpty[ h ] + 1.5f )
			s_rgszHad[ h ][ 0 ] = 0;
	}
}

static void RcVrInfo_f( void )
{
	gEngfuncs.Con_Printf( "ReCoF VR: %s, eye %u x %u, turn %.0f, hands %s %s, eyes drawn %d\n", s_bActive ? "on" : "off", s_iEyeW, s_iEyeH,
		s_flTurnYaw, s_rgHand[ 0 ].valid ? "left" : "-", s_rgHand[ 1 ].valid ? "right" : "-", s_bEyesDrawn ? 1 : 0 );
	for ( int h = 0; h < 2; h++ )
		gEngfuncs.Con_Printf( "  %s hand: %s%s%s\n", h ? "right" : "left", RcVrHands_Name( h )[ 0 ] ? RcVrHands_Name( h ) : "empty", h == s_iGun ? ", the main weapon" : "",
			h == s_iAim ? ", aims" : "" );
	if ( RcVrPair() )
		gEngfuncs.Con_Printf( "  rounds: left %d, right %d\n", RcVrPairRounds( 0 ), RcVrPairRounds( 1 ) );
	else if ( gHUD.m_Ammo.m_pWeapon )
		gEngfuncs.Con_Printf( "  %s: %d rounds and %d\n", gHUD.m_Ammo.m_pWeapon->szName, gHUD.m_Ammo.m_pWeapon->iClip, gWR.CountAmmo( gHUD.m_Ammo.m_pWeapon->iAmmoType ) );
	if ( s_Object.kind != RCVP_NONE )
		gEngfuncs.Con_Printf( "  panel %d, %.3f m wide of %.0f x %.0f; fingertips %.3f %.3f %.3f and %.3f %.3f %.3f\n", s_Object.kind, s_Object.width, s_Object.w, s_Object.h,
			s_rgTipAt[ 0 ][ 0 ], s_rgTipAt[ 0 ][ 1 ], s_rgTipAt[ 0 ][ 2 ], s_rgTipAt[ 1 ][ 0 ], s_rgTipAt[ 1 ][ 1 ], s_rgTipAt[ 1 ][ 2 ] );
}

static void __stdcall RcVrSwap( HDC hDC );

static int RcVrMagMsg( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	s_iMagGun = READ_BYTE();
	s_iMag = READ_BYTE();
	s_bMagWorks = ( s_iMag & 8 ) != 0;
	s_iMag &= 7;
	s_iMagReserve = READ_BYTE();
	return 1;
}

bool RcVR_Init( void )
{
	if ( !gEngfuncs.CheckParm( (char *)"-vr", NULL ) && !gEngfuncs.CheckParm( (char *)"-openvr", NULL ) )
		return false;

	rc_vr_scale			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_scale", "37.5", FCVAR_ARCHIVE );
	rc_vr_snapturn		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_snapturn", "45", FCVAR_ARCHIVE );
	rc_vr_turnspeed		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_turnspeed", "180", FCVAR_ARCHIVE );
	rc_vr_aimpitch		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_aimpitch", "35", FCVAR_ARCHIVE );
	rc_vr_hand_fwd		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hand_fwd", "0", FCVAR_ARCHIVE );
	rc_vr_hand_right	= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hand_right", "0", FCVAR_ARCHIVE );
	rc_vr_hand_up		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hand_up", "0", FCVAR_ARCHIVE );
	rc_vr_hidearms		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hidearms", "1", FCVAR_ARCHIVE );
	rc_vr_hud_dist		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hud_dist", "1.6", FCVAR_ARCHIVE );
	rc_vr_hud_width		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hud_width", "1.5", FCVAR_ARCHIVE );	// about 50 degrees: the HUD's corners stay out of the lenses' blurry edges
	rc_vr_menu_dist		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_menu_dist", "1.8", FCVAR_ARCHIVE );
	rc_vr_menu_width	= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_menu_width", "2.2", FCVAR_ARCHIVE );
	rc_vr_movehand		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_movehand", "0", FCVAR_ARCHIVE );
	rc_vr_lean			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_lean", "24", FCVAR_ARCHIVE );
	rc_vr_renderscale	= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_renderscale", "1", FCVAR_ARCHIVE );
	rc_vr_mirror		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_mirror", "1", FCVAR_ARCHIVE );
	rc_vr_lefthand		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_lefthand", "1", FCVAR_ARCHIVE );
	rc_vr_swing			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_swing", "2.2", FCVAR_ARCHIVE );
	rc_vr_holsters		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_holsters", "1", FCVAR_ARCHIVE );
	rc_vr_hip_drop		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hip_drop", "0.6", FCVAR_ARCHIVE );
	rc_vr_physcrouch	= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_physcrouch", "1", FCVAR_ARCHIVE );
	rc_vr_twohand		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_twohand", "1", FCVAR_ARCHIVE );
	rc_vr_msaa			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_msaa", "4", FCVAR_ARCHIVE );
	rc_vr_vignette		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_vignette", "0", FCVAR_ARCHIVE );
	rc_vr_handshots		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_handshots", "1", FCVAR_ARCHIVE );
	rc_vr_handscale		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_handscale", "1", FCVAR_ARCHIVE );
	rc_vr_roomscale		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_roomscale", "1", FCVAR_ARCHIVE );
	rc_vr_mainhand		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_mainhand", "1", FCVAR_ARCHIVE );
	rc_vr_holdgrip		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_holdgrip", "0", FCVAR_ARCHIVE );
	rc_vr_reload		= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_reload", "1", FCVAR_ARCHIVE );
	rc_vr_hints			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_hints", "0", FCVAR_ARCHIVE );
	rc_vr_pump			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_pump", "1", FCVAR_ARCHIVE );
	gEngfuncs.pfnHookUserMsg( (char *)"RcVrMag", RcVrMagMsg );
	gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_menu", "1", FCVAR_ARCHIVE );	// B633: rc_vrmenu.cpp
	for ( int c = 0; c < RCVC_COUNT; c++ )
	{
		static char s_rgszBind[ RCVC_COUNT ][ 24 ];
		_snprintf( s_rgszBind[ c ], sizeof( s_rgszBind[ c ] ) - 1, "rc_vr_bind_%s", s_rgControls[ c ].id );
		s_rgpBind[ c ] = gEngfuncs.pfnRegisterVariable( s_rgszBind[ c ], (char *)s_rgControls[ c ].action, FCVAR_ARCHIVE );
	}
	rc_vr_debug			= gEngfuncs.pfnRegisterVariable( (char *)"rc_vr_debug", "0", 0 );
	gEngfuncs.pfnAddCommand( (char *)"rc_vr_recenter", RcVrRecentre_f );
	gEngfuncs.pfnAddCommand( (char *)"rc_vr_info", RcVrInfo_f );

	s_hOpenVR = LoadLibraryA( "openvr_api.dll" );
	if ( !s_hOpenVR )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: openvr_api.dll is missing next to cof.exe (error %lu); VR stays off\n", GetLastError() );
		return false;
	}

	RcVR_InitInternal2_t pfnInit = (RcVR_InitInternal2_t)GetProcAddress( s_hOpenVR, "VR_InitInternal2" );
	RcVR_GetGenericInterface_t pfnGet = (RcVR_GetGenericInterface_t)GetProcAddress( s_hOpenVR, "VR_GetGenericInterface" );
	RcVR_GetErrorText_t pfnText = (RcVR_GetErrorText_t)GetProcAddress( s_hOpenVR, "VR_GetVRInitErrorAsEnglishDescription" );
	s_pfnShutdown = (RcVR_ShutdownInternal_t)GetProcAddress( s_hOpenVR, "VR_ShutdownInternal" );
	if ( !pfnInit || !pfnGet || !s_pfnShutdown )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: openvr_api.dll lacks VR_InitInternal2; VR stays off\n" );
		return false;
	}

	vr::EVRInitError err = vr::VRInitError_None;
	pfnInit( &err, vr::VRApplication_Scene, NULL );
	if ( err != vr::VRInitError_None )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: SteamVR did not start: %s (%d); VR stays off\n", pfnText ? pfnText( err ) : "", (int)err );
		return false;
	}

	s_pSystem = (vr::IVRSystem *)pfnGet( vr::IVRSystem_Version, &err );
	if ( !s_pSystem )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: no %s (%d); VR stays off\n", vr::IVRSystem_Version, (int)err );
		s_pfnShutdown();
		return false;
	}
	s_pComp = (vr::IVRCompositor *)pfnGet( vr::IVRCompositor_Version, &err );
	if ( !s_pComp )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: no %s (%d); VR stays off\n", vr::IVRCompositor_Version, (int)err );
		s_pfnShutdown();
		return false;
	}

	s_pModels = (vr::IVRRenderModels *)pfnGet( vr::IVRRenderModels_Version, &err );

	HMODULE hGL = GetModuleHandleA( "opengl32.dll" );
	RcVrSetSwapHook_t pfnHook = hGL ? (RcVrSetSwapHook_t)GetProcAddress( hGL, "RcVrSetSwapHook" ) : NULL;
	s_pfnSetEye = hGL ? (RcVrSetEye_t)GetProcAddress( hGL, "RcVrSetEye" ) : NULL;
	if ( !pfnHook || !s_pfnSetEye )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: this opengl32.dll has no VR exports (an old or a foreign wrapper); VR stays off\n" );
		s_pfnShutdown();
		return false;
	}

	char szSystem[ 128 ] = "", szModel[ 128 ] = "";
	s_pSystem->GetStringTrackedDeviceProperty( vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_TrackingSystemName_String, szSystem, sizeof( szSystem ) );
	s_pSystem->GetStringTrackedDeviceProperty( vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_ModelNumber_String, szModel, sizeof( szModel ) );

	s_pSystem->GetRecommendedRenderTargetSize( &s_iEyeW, &s_iEyeH );
	float flScale = rc_vr_renderscale->value;
	if ( flScale < 0.4f ) flScale = 0.4f;
	if ( flScale > 2.0f ) flScale = 2.0f;
	s_iEyeW = (uint32_t)( s_iEyeW * flScale ) & ~3u;
	s_iEyeH = (uint32_t)( s_iEyeH * flScale ) & ~3u;

	for ( int e = 0; e < 2; e++ )
	{
		float l, r, top, bottom;
		s_pSystem->GetProjectionRaw( e ? vr::Eye_Right : vr::Eye_Left, &l, &r, &top, &bottom );
		// OpenVR's top is the downward tangent and its bottom the upward one (ComposeProjection)
		s_rgTan[ e ][ 0 ] = l;
		s_rgTan[ e ][ 1 ] = r;
		s_rgTan[ e ][ 2 ] = top < bottom ? top : bottom;
		s_rgTan[ e ][ 3 ] = top < bottom ? bottom : top;
		s_rgEyeToHead[ e ] = s_pSystem->GetEyeToHeadTransform( e ? vr::Eye_Right : vr::Eye_Left );
	}

	s_pComp->SetTrackingSpace( vr::TrackingUniverseStanding );
	pfnHook( RcVrSwap );

	// the headset paces the frames: smooth frames and the weapon model's own field of view stand aside in code
	// (rc_smooth.cpp, rc_client.cpp), so the player's flat settings in config.cfg stay as they are. gl_ztrick
	// (not saved) would alternate the depth range at every R_Clear, and with two eyes a frame each eye would
	// always get the same half without a depth clear
	if ( gEngfuncs.pfnGetCvarPointer( "gl_ztrick" ) )
		gEngfuncs.Cvar_SetValue( (char *)"gl_ztrick", 0 );

	s_bActive = true;
	gEngfuncs.Con_Printf( "ReCoF VR: on, %s %s, eyes %u x %u, left eye tangents %.2f %.2f %.2f %.2f, IPD %.1f mm\n", szSystem, szModel, s_iEyeW, s_iEyeH,
		s_rgTan[ 0 ][ 0 ], s_rgTan[ 0 ][ 1 ], s_rgTan[ 0 ][ 2 ], s_rgTan[ 0 ][ 3 ],
		( s_rgEyeToHead[ 1 ].m[ 0 ][ 3 ] - s_rgEyeToHead[ 0 ].m[ 0 ][ 3 ] ) * 1000 );
	gEngfuncs.Con_Printf( "ReCoF VR: left stick moves, right stick turns (up jumps, down crouches), right trigger fires, right grip uses, A reloads, B quick slots, "
		"X inventory, Y menu, left trigger secondary, left grip dodges, left stick click sprints; both grips held recentre\n" );

	// the first poses
	s_pComp->WaitGetPoses( s_rgPoses, vr::k_unMaxTrackedDeviceCount, NULL, 0 );
	s_bPoses = true;
	return true;
}

bool RcVR_Active( void )
{
	return s_bActive;
}

bool RcVR_SecondEye( void )
{
	return s_bSecondEye;
}

// ------------------------------------------------------------------------------------------------------------
// GL resources (made on the first frame, with the engine's context current)

static void *RcVrGL( const char *name, const char *ext )
{
	void *p = (void *)gl.wglGetProcAddress( name );
	if ( !p && ext )
		p = (void *)gl.wglGetProcAddress( ext );
	return p;
}

// B537: the engine numbers its textures itself, from 1 up, without glGenTextures (GL_DRAW.C GL_LoadTexture2,
// texture_extension_number), and the driver's glGenTextures gives the lowest free name (NVIDIA: 301 after 1 to
// 300 are bound, and names the engine freed): the next level's textures were uploaded into the eyes and the
// screen. The client keeps its own textures from 1 << 25 for this (gl_texloader.cpp); these come from there too.
extern int current_ext_texture_id;	// gl_texloader.cpp

static GLuint RcVrTexName( void )
{
	return (GLuint)current_ext_texture_id++;
}

static bool RcVrMakeEye( int e )
{
	s_rgEyeTex[ e ] = RcVrTexName();
	gl.glBindTexture( GL_TEXTURE_2D, s_rgEyeTex[ e ] );
	gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	gl.glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, s_iEyeW, s_iEyeH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );

	s_gl.GenRenderbuffers( 1, &s_rgDepth[ e ] );
	s_gl.BindRenderbuffer( GL_RENDERBUFFER, s_rgDepth[ e ] );
	s_gl.RenderbufferStorage( GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, s_iEyeW, s_iEyeH );

	s_gl.GenFramebuffers( 1, &s_rgFbo[ e ] );
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_rgFbo[ e ] );
	s_gl.FramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_rgEyeTex[ e ], 0 );
	s_gl.FramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_rgDepth[ e ] );
	s_gl.FramebufferRenderbuffer( GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_rgDepth[ e ] );
	GLenum status = s_gl.CheckFramebufferStatus( GL_FRAMEBUFFER );

	gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );
	gl.glClearColor( 0, 0, 0, 1 );
	gl.glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, 0 );
	s_gl.BindRenderbuffer( GL_RENDERBUFFER, 0 );

	if ( status != GL_FRAMEBUFFER_COMPLETE )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: eye framebuffer %d is incomplete (0x%x)\n", e, status );
		return false;
	}
	return true;
}

static const char *s_pszVrVertex =
	"void main() { gl_Position = ftransform(); gl_TexCoord[0] = gl_MultiTexCoord0; gl_FrontColor = gl_Color; }\n";
// opaque 0: the HUD, dark parts see-through; 1: a panel; 2 (B633): glass, what is drawn is solid and the rest a dark
// pane the world shows through; 3 (B645): cut out along its black
static const char *s_pszVrFragment =
	"uniform sampler2D tex; uniform float opaque; uniform float fade;\n"
	"void main() {\n"
	"  vec4 c = texture2D( tex, gl_TexCoord[0].xy );\n"
	"  float a = max( c.r, max( c.g, c.b ) );\n"
	"  if ( opaque > 2.5 ) {\n"
	"    gl_FragColor = vec4( c.rgb, clamp( a * 16.0, 0.0, 1.0 ) * fade );\n"
	"    return;\n"
	"  }\n"
	"  if ( opaque > 1.5 ) {\n"
	"    gl_FragColor = vec4( c.rgb, max( clamp( a * 16.0, 0.0, 1.0 ), 0.3 ) * fade );\n"
	"    return;\n"
	"  }\n"
	"  vec3 rgb = opaque > 0.5 ? c.rgb : c.rgb / max( a, 0.004 );\n"
	"  a = opaque > 0.5 ? 1.0 : clamp( a * 1.6, 0.0, 1.0 );\n"
	"  gl_FragColor = vec4( rgb, a * fade );\n"
	"}\n";

static bool RcVrMakeMsEye( int e )
{
	s_gl.GenRenderbuffers( 1, &s_rgMsColor[ e ] );
	s_gl.BindRenderbuffer( GL_RENDERBUFFER, s_rgMsColor[ e ] );
	s_gl.RenderbufferStorageMultisample( GL_RENDERBUFFER, s_iSamples, GL_RGBA8, s_iEyeW, s_iEyeH );
	s_gl.GenRenderbuffers( 1, &s_rgMsDepth[ e ] );
	s_gl.BindRenderbuffer( GL_RENDERBUFFER, s_rgMsDepth[ e ] );
	s_gl.RenderbufferStorageMultisample( GL_RENDERBUFFER, s_iSamples, GL_DEPTH24_STENCIL8, s_iEyeW, s_iEyeH );
	s_gl.GenFramebuffers( 1, &s_rgMsFbo[ e ] );
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_rgMsFbo[ e ] );
	s_gl.FramebufferRenderbuffer( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_rgMsColor[ e ] );
	s_gl.FramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_rgMsDepth[ e ] );
	s_gl.FramebufferRenderbuffer( GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_rgMsDepth[ e ] );
	GLenum status = s_gl.CheckFramebufferStatus( GL_FRAMEBUFFER );
	if ( status == GL_FRAMEBUFFER_COMPLETE )
	{
		gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );
		gl.glClearColor( 0, 0, 0, 1 );
		gl.glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );
	}
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, 0 );
	s_gl.BindRenderbuffer( GL_RENDERBUFFER, 0 );
	if ( status != GL_FRAMEBUFFER_COMPLETE )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: %dx multisampling refused (0x%x), the eyes go without\n", s_iSamples, status );
		return false;
	}
	return true;
}

static bool RcVrMakeGL( void )
{
	if ( s_iGLState )
		return s_iGLState > 0;
	s_iGLState = -1;

	// B532: the first swap is the main menu, before any map: the client's GL table (glmanager.cpp) is loaded by
	// the first HUD_VidInit, at the first map. Load it here, with the engine's context current (VidInit does
	// nothing once it is loaded).
	if ( !gl.IsGLAllowed() )
	{
		gl.VidInit();
		if ( !gl.IsGLAllowed() || !gl.wglGetProcAddress )
		{
			gEngfuncs.Con_Printf( "ReCoF VR: the client's OpenGL functions did not load, the headset gets no picture\n" );
			return false;
		}
	}

	s_gl.GenFramebuffers = (RcGlGenFramebuffers_t)RcVrGL( "glGenFramebuffers", "glGenFramebuffersEXT" );
	s_gl.BindFramebuffer = (RcGlBindFramebuffer_t)RcVrGL( "glBindFramebuffer", "glBindFramebufferEXT" );
	s_gl.FramebufferTexture2D = (RcGlFramebufferTexture2D_t)RcVrGL( "glFramebufferTexture2D", "glFramebufferTexture2DEXT" );
	s_gl.GenRenderbuffers = (RcGlGenRenderbuffers_t)RcVrGL( "glGenRenderbuffers", "glGenRenderbuffersEXT" );
	s_gl.BindRenderbuffer = (RcGlBindRenderbuffer_t)RcVrGL( "glBindRenderbuffer", "glBindRenderbufferEXT" );
	s_gl.RenderbufferStorage = (RcGlRenderbufferStorage_t)RcVrGL( "glRenderbufferStorage", "glRenderbufferStorageEXT" );
	s_gl.FramebufferRenderbuffer = (RcGlFramebufferRenderbuffer_t)RcVrGL( "glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT" );
	s_gl.CheckFramebufferStatus = (RcGlCheckFramebufferStatus_t)RcVrGL( "glCheckFramebufferStatus", "glCheckFramebufferStatusEXT" );
	s_gl.RenderbufferStorageMultisample = (RcGlRenderbufferStorageMultisample_t)RcVrGL( "glRenderbufferStorageMultisample", "glRenderbufferStorageMultisampleEXT" );
	s_gl.BlitFramebuffer = (RcGlBlitFramebuffer_t)RcVrGL( "glBlitFramebuffer", "glBlitFramebufferEXT" );
	s_gl.ActiveTexture = (RcGlActiveTexture_t)RcVrGL( "glActiveTexture", "glActiveTextureARB" );
	HMODULE hGL = GetModuleHandleA( "opengl32.dll" );
	s_gl.LineWidth = (RcGlLineWidth_t)GetProcAddress( hGL, "glLineWidth" );
	s_gl.PointSize = (RcGlPointSize_t)GetProcAddress( hGL, "glPointSize" );

	if ( !s_gl.GenFramebuffers || !s_gl.BindFramebuffer || !s_gl.FramebufferTexture2D || !s_gl.GenRenderbuffers || !s_gl.BindRenderbuffer ||
		!s_gl.RenderbufferStorage || !s_gl.FramebufferRenderbuffer || !s_gl.CheckFramebufferStatus || !s_gl.LineWidth || !s_gl.PointSize )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: the driver has no framebuffer objects (OpenGL %s)\n", (const char *)gl.glGetString( GL_VERSION ) );
		return false;
	}

	GLint iOldTex = 0;
	gl.glGetIntegerv( GL_TEXTURE_BINDING_2D, &iOldTex );
	bool ok = RcVrMakeEye( 0 ) && RcVrMakeEye( 1 );

	// multisampling: the engine draws into multisampled eyes, resolved into the eye textures before the 2D
	s_iSamples = 0;
	if ( ok && rc_vr_msaa->value >= 2 && s_gl.RenderbufferStorageMultisample && s_gl.BlitFramebuffer )
	{
		GLint iMax = 0;
		gl.glGetIntegerv( GL_MAX_SAMPLES, &iMax );
		s_iSamples = (int)rc_vr_msaa->value;
		if ( s_iSamples > iMax )
			s_iSamples = iMax;
		if ( s_iSamples < 2 || !RcVrMakeMsEye( 0 ) || !RcVrMakeMsEye( 1 ) )
			s_iSamples = 0;
	}

	s_texScreen = RcVrTexName();
	gl.glBindTexture( GL_TEXTURE_2D, iOldTex );
	if ( !ok )
		return false;

	if ( RcGlslInit() )
	{
		static const int rgIndex[] = { 0 };
		static const char *rgName[] = { NULL };
		s_iProgram = RcGlslProgram( "vr screen", s_pszVrVertex, s_pszVrFragment, rgIndex, rgName );
		if ( s_iProgram )
		{
			s_iProgTex = rcgl.glGetUniformLocation( s_iProgram, "tex" );
			s_iProgOpaque = rcgl.glGetUniformLocation( s_iProgram, "opaque" );
			s_iProgFade = rcgl.glGetUniformLocation( s_iProgram, "fade" );
		}
	}

	// the desktop window must not wait for the monitor: the headset paces the game
	RcWglSwapInterval_t pfnSwap = (RcWglSwapInterval_t)RcVrGL( "wglSwapIntervalEXT", NULL );
	if ( pfnSwap )
		pfnSwap( 0 );

	gEngfuncs.Con_Printf( "ReCoF VR: OpenGL %s, eye framebuffers ready, %dx multisampling, screen shader %s\n", (const char *)gl.glGetString( GL_VERSION ),
		s_iSamples, s_iProgram ? "on" : "off (additive)" );
	s_iGLState = 1;
	return true;
}

// ------------------------------------------------------------------------------------------------------------
// poses, hands and the head in the game

// B636: the palm's place on the controller. SteamVR knows it for each kind of controller ("handgrip" of its model);
// the pose itself is of a point near the front of it, about 10 cm before the palm on the Touch controllers
static const float *RcVrGripAt( RcVrHand_t &hand, int h )
{
	if ( hand.gripIndex == hand.index + 1 )
		return hand.gripAt;
	// until SteamVR gives it, and for controllers without one: the Touch's
	hand.gripAt[ 0 ] = 0; hand.gripAt[ 1 ] = -0.035f; hand.gripAt[ 2 ] = 0.094f;
	char szModel[ 256 ] = "";
	s_pSystem->GetStringTrackedDeviceProperty( hand.index, vr::Prop_RenderModelName_String, szModel, sizeof( szModel ) );
	vr::RenderModel_ComponentState_t st;
	vr::RenderModel_ControllerMode_State_t mode;
	memset( &mode, 0, sizeof( mode ) );
	bool bFound = s_pModels && szModel[ 0 ] && s_pModels->GetComponentState( szModel, vr::k_pch_Controller_Component_HandGrip, &hand.state, &mode, &st );
	if ( bFound )
	{
		float p[ 3 ], len;
		RcVrColumn( st.mTrackingToComponentLocal, 3, p );
		len = sqrtf( p[ 0 ] * p[ 0 ] + p[ 1 ] * p[ 1 ] + p[ 2 ] * p[ 2 ] );
		if ( len > 0.001f && len < 0.25f )
			memcpy( hand.gripAt, p, sizeof( p ) );
		else
			bFound = false;
	}
	if ( bFound || ++hand.gripTries > 900 )	// the model may still be loading
	{
		hand.gripIndex = hand.index + 1;
		hand.gripTries = 0;
		gEngfuncs.Con_Printf( "ReCoF VR: %s hand on %s, palm at %.1f %.1f %.1f cm%s\n", h ? "right" : "left", szModel,
			hand.gripAt[ 0 ] * 100, hand.gripAt[ 1 ] * 100, hand.gripAt[ 2 ] * 100, bFound ? "" : " (SteamVR gives none)" );
	}
	return hand.gripAt;
}

static void RcVrUpdateHand( int h, const float *headGame, const float *headTrack, float yaw )
{
	RcVrHand_t &hand = s_rgHand[ h ];
	hand.index = s_pSystem->GetTrackedDeviceIndexForControllerRole( h ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand );
	hand.valid = hand.index != vr::k_unTrackedDeviceIndexInvalid && hand.index < vr::k_unMaxTrackedDeviceCount && s_rgPoses[ hand.index ].bPoseIsValid;
	if ( !hand.valid )
		return;

	const vr::HmdMatrix34_t &m = s_rgPoses[ hand.index ].mDeviceToAbsoluteTracking;
	float scale = rc_vr_scale->value;

	// tracking axes, the forward pitched down by rc_vr_aimpitch round the controller's right axis
	float tr[ 3 ], tu[ 3 ], tb[ 3 ], tf[ 3 ];
	RcVrColumn( m, 0, tr );
	RcVrColumn( m, 1, tu );
	RcVrColumn( m, 2, tb );
	tf[ 0 ] = -tb[ 0 ]; tf[ 1 ] = -tb[ 1 ]; tf[ 2 ] = -tb[ 2 ];
	float a = rc_vr_aimpitch->value * RCVR_PI / 180, ca = cosf( a ), sa = sinf( a );
	float f2[ 3 ], u2[ 3 ];
	for ( int i = 0; i < 3; i++ )
	{
		f2[ i ] = tf[ i ] * ca - tu[ i ] * sa;
		u2[ i ] = tf[ i ] * sa + tu[ i ] * ca;
	}
	memcpy( hand.tfwd, f2, sizeof( f2 ) );
	memcpy( hand.tup, u2, sizeof( u2 ) );

	// the palm on the controller, and the player's own correction along the aim (cm)
	const float *at = RcVrGripAt( hand, h );
	float gf = rc_vr_hand_fwd->value * 0.01f, gr = rc_vr_hand_right->value * 0.01f, gu = rc_vr_hand_up->value * 0.01f;
	if ( !h )
		gr = -gr;
	for ( int i = 0; i < 3; i++ )
	{
		hand.tpos[ i ] = m.m[ i ][ 3 ] + tr[ i ] * at[ 0 ] + tu[ i ] * at[ 1 ] + tb[ i ] * at[ 2 ] +
			f2[ i ] * gf + tr[ i ] * gr + u2[ i ] * gu;
	}

	float off[ 3 ] = { hand.tpos[ 0 ] - headTrack[ 0 ], hand.tpos[ 1 ] - headTrack[ 1 ], hand.tpos[ 2 ] - headTrack[ 2 ] };
	float g[ 3 ];
	RcVrDirToGame( off, g, yaw );
	for ( int i = 0; i < 3; i++ )
		hand.pos[ i ] = headGame[ i ] + g[ i ] * scale;

	RcVrDirToGame( f2, hand.fwd, yaw );
	RcVrDirToGame( tr, hand.right, yaw );
	RcVrDirToGame( u2, hand.up, yaw );
	RcVrAngles( hand.fwd, hand.right, hand.up, hand.angles );
}

// degrees from the aim up to the controller's handle: rc_vr_aimpitch turns the aim, not the handle
static float RcVrHandleAngle( void )
{
	return rc_vr_aimpitch->value + 25;
}

// the length of the player's palm in the game, wrist to knuckles, which sizes the hands and what they hold
static float RcVrPalm( void )
{
	return 0.097f * rc_vr_scale->value * ( rc_vr_handscale->value > 0.1f ? rc_vr_handscale->value : 1 );
}

// where the shots leave from: over the hand that aims, on the barrel's line
static void RcVrGunOrigin( float *o )
{
	const RcVrHand_t &G = s_rgHand[ s_iAim ];
	float left = 0, up = 0;
	RcVrHands_Muzzle( s_iAim, RcVrPalm(), left, up );
	for ( int i = 0; i < 3; i++ )
		o[ i ] = G.pos[ i ] - G.right[ i ] * left + G.up[ i ] * up;
}

// the head centre in the game from the game's eye, and the hands; called once a frame from the first pass and
// from CL_CreateMove (which runs before the view)
static void RcVrUpdateBody( const float *gameEye, float yaw, bool bOwnView )
{
	if ( !RcVrHmdValid() )
		return;

	const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float head[ 3 ] = { m.m[ 0 ][ 3 ], m.m[ 1 ][ 3 ], m.m[ 2 ][ 3 ] };

	if ( s_bRecentre )
	{
		s_bRecentre = false;
		memcpy( s_rgRef, head, sizeof( head ) );
		// the head's current direction becomes the game's current view direction
		float ang[ 3 ];
		gEngfuncs.GetViewAngles( ang );
		s_flTurnYaw = ang[ 1 ] - RcVrHmdYaw();
		yaw = bOwnView ? s_flTurnYaw : yaw;
		s_flCamHmdYaw = RcVrHmdYaw();	// B633: a camera's view straight ahead too, from its next picture
		s_bScreenPlaced = false;		// and a menu's panel before the head again
		gEngfuncs.Con_Printf( "ReCoF VR: recentred (head %.2f m high)\n", head[ 1 ] );
	}

	float off[ 3 ] = { head[ 0 ] - s_rgRef[ 0 ], head[ 1 ] - s_rgRef[ 1 ], head[ 2 ] - s_rgRef[ 2 ] };
	float g[ 3 ];
	RcVrDirToGame( off, g, yaw );
	float scale = rc_vr_scale->value;
	for ( int i = 0; i < 3; i++ )
		g[ i ] *= scale;

	if ( bOwnView )
	{
		// the head leans this far from the body, which walks after it (RcVR_CreateMove); held back by a wall, the rest of
		// the step is dropped, so a step back is one at once
		float lean = rc_vr_lean->value;
		float len = sqrtf( g[ 0 ] * g[ 0 ] + g[ 1 ] * g[ 1 ] );
		if ( len > lean && len > 0 )
		{
			float rest[ 2 ] = { g[ 0 ] * ( 1 - lean / len ), g[ 1 ] * ( 1 - lean / len ) };
			g[ 0 ] -= rest[ 0 ];
			g[ 1 ] -= rest[ 1 ];
			if ( rc_vr_roomscale->value )
				RcVrShiftRef( rest );
		}
		if ( g[ 2 ] > 16 ) g[ 2 ] = 16;
		if ( g[ 2 ] < ( s_bPhysCrouch ? -56 : -40 ) ) g[ 2 ] = s_bPhysCrouch ? -56 : -40;
	}

	for ( int i = 0; i < 3; i++ )
		s_rgHeadGame[ i ] = gameEye[ i ] + g[ i ];
	if ( bOwnView && s_bPhysCrouch )
	{
		if ( s_rgHeadGame[ 2 ] > s_flFeetZ + 34 ) s_rgHeadGame[ 2 ] = s_flFeetZ + 34;
		if ( s_rgHeadGame[ 2 ] < s_flFeetZ + 12 ) s_rgHeadGame[ 2 ] = s_flFeetZ + 12;
	}
	s_flBaseYaw = yaw;

	RcVrUpdateHand( 0, s_rgHeadGame, head, yaw );
	RcVrUpdateHand( 1, s_rgHeadGame, head, yaw );

	// two hands: the free hand's grip held with it 10 to 80 cm in front of the weapon's hand (R) (within 45 degrees of
	// where the gun points) aims along the line from R to it (L), R's roll kept. B636: a
	// thing held by its handle, as an axe, has the handle on that line instead; and the free hand right beside the
	// other holds a pistol with it without turning it
	RcVrHand_t &L = s_rgHand[ !s_iGun ], &R = s_rgHand[ s_iGun ];
	bool bGrip = ( L.state.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_Grip ) ) != 0;
	s_bTwoHand = false;
	if ( bOwnView && rc_vr_twohand->value && L.valid && R.valid && bGrip && !RcVrHands_Holds( !s_iGun ) &&
		!s_iMagHand && !s_bRoundGrip && !s_bSlideGrab && !( s_bMagGrab && s_bMagFront ) )
	{
		const bool bHandle = RcVrHands_ByHandle( s_iGun );
		float a = bHandle ? RcVrHandleAngle() * RCVR_PI / 180 : 0, ca = cosf( a ), sa = sinf( a );
		float d[ 3 ] = { L.tpos[ 0 ] - R.tpos[ 0 ], L.tpos[ 1 ] - R.tpos[ 1 ], L.tpos[ 2 ] - R.tpos[ 2 ] };
		float len = sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] );
		s_bTwoHand = len < 0.16f && RcVrHands_Holds( s_iGun ) && !bHandle;
		if ( len > 0.1f && len < 0.8f )
		{
			float c = 0;
			for ( int i = 0; i < 3; i++ )
			{
				d[ i ] /= len;
				c += d[ i ] * ( R.tfwd[ i ] * ca + R.tup[ i ] * sa );
			}
			if ( c > 0.707f )
			{
				float f[ 3 ], r[ 3 ], u[ 3 ];
				RcVrDirToGame( d, f, yaw );
				// the right axis from the right hand, made square to the line
				float k = R.right[ 0 ] * f[ 0 ] + R.right[ 1 ] * f[ 1 ] + R.right[ 2 ] * f[ 2 ];
				for ( int i = 0; i < 3; i++ )
					r[ i ] = R.right[ i ] - f[ i ] * k;
				float rl = sqrtf( r[ 0 ] * r[ 0 ] + r[ 1 ] * r[ 1 ] + r[ 2 ] * r[ 2 ] );
				if ( rl > 0.01f )
				{
					s_bTwoHand = true;
					for ( int i = 0; i < 3; i++ )
						r[ i ] /= rl;
					// up = right x forward (game axes: forward x, left y, up z; right is -left)
					u[ 0 ] = r[ 1 ] * f[ 2 ] - r[ 2 ] * f[ 1 ];
					u[ 1 ] = r[ 2 ] * f[ 0 ] - r[ 0 ] * f[ 2 ];
					u[ 2 ] = r[ 0 ] * f[ 1 ] - r[ 1 ] * f[ 0 ];
					// the line is the aim, or the handle, which stands its angle over the aim
					for ( int i = 0; i < 3; i++ )
					{
						R.fwd[ i ] = f[ i ] * ca - u[ i ] * sa;
						R.up[ i ] = f[ i ] * sa + u[ i ] * ca;
						R.right[ i ] = r[ i ];
					}
					RcVrDirToTracking( R.fwd, R.tfwd, yaw );
					RcVrDirToTracking( R.up, R.tup, yaw );
					RcVrAngles( R.fwd, R.right, R.up, R.angles );
				}
			}
		}
	}
}

// an eye's game origin and angles
static void RcVrEye( int e, float *origin, float *angles )
{
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	vr::HmdMatrix34_t eye;
	RcVrMul34( hmd, s_rgEyeToHead[ e ], eye );

	float scale = rc_vr_scale->value;
	float off[ 3 ] = { eye.m[ 0 ][ 3 ] - hmd.m[ 0 ][ 3 ], eye.m[ 1 ][ 3 ] - hmd.m[ 1 ][ 3 ], eye.m[ 2 ][ 3 ] - hmd.m[ 2 ][ 3 ] };
	float g[ 3 ];
	RcVrDirToGame( off, g, s_flBaseYaw );
	for ( int i = 0; i < 3; i++ )
		origin[ i ] = s_rgHeadGame[ i ] + g[ i ] * scale;

	float tr[ 3 ], tu[ 3 ], tb[ 3 ], tf[ 3 ], f[ 3 ], r[ 3 ], u[ 3 ];
	RcVrColumn( eye, 0, tr );
	RcVrColumn( eye, 1, tu );
	RcVrColumn( eye, 2, tb );
	tf[ 0 ] = -tb[ 0 ]; tf[ 1 ] = -tb[ 1 ]; tf[ 2 ] = -tb[ 2 ];
	RcVrDirToGame( tf, f, s_flBaseYaw );
	RcVrDirToGame( tr, r, s_flBaseYaw );
	RcVrDirToGame( tu, u, s_flBaseYaw );
	RcVrAngles( f, r, u, angles );
}

// ------------------------------------------------------------------------------------------------------------
// the passes (view.cpp V_CalcRefdef)

// the window's client size (gHUD.m_scrinfo is only filled once a level has loaded)
static void RcVrWindowSize( int &w, int &h )
{
	RECT rc;
	if ( s_hWnd && GetClientRect( s_hWnd, &rc ) && rc.right > rc.left && rc.bottom > rc.top )
	{
		w = rc.right - rc.left;
		h = rc.bottom - rc.top;
		return;
	}
	w = ScreenWidth > 0 ? ScreenWidth : 640;
	h = ScreenHeight > 0 ? ScreenHeight : 480;
}

// the multisampled eyes into the eye textures, once a frame after the 3D
static void RcVrResolve( void )
{
	if ( s_bResolved || !s_iSamples )
		return;
	s_bResolved = true;
	for ( int e = 0; e < 2; e++ )
	{
		s_gl.BindFramebuffer( GL_READ_FRAMEBUFFER, s_rgMsFbo[ e ] );
		s_gl.BindFramebuffer( GL_DRAW_FRAMEBUFFER, s_rgFbo[ e ] );
		// B645: the depth too for a lock's panel, which the hands are in front of
		s_gl.BlitFramebuffer( 0, 0, s_iEyeW, s_iEyeH, 0, 0, s_iEyeW, s_iEyeH, GL_COLOR_BUFFER_BIT | ( s_Object.kind ? GL_DEPTH_BUFFER_BIT : 0 ), GL_NEAREST );
	}
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, 0 );
}

static void RcVrBindEye( int e )
{
	int winW, winH;
	RcVrWindowSize( winW, winH );
	s_bResolved = false;
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_iSamples ? s_rgMsFbo[ e ] : s_rgFbo[ e ] );
	s_bEyeBound = true;
	s_iBoundEye = e;
	gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );
	if ( s_pfnSetEye )
		s_pfnSetEye( 1, s_rgTan[ e ][ 0 ], s_rgTan[ e ][ 1 ], s_rgTan[ e ][ 2 ], s_rgTan[ e ][ 3 ], s_iEyeW, s_iEyeH, winW, winH );
}

static void RcVrUnbindEye( void )
{
	if ( s_pfnSetEye )
		s_pfnSetEye( 0, 0, 0, 0, 0, 0, 0, 0, 0 );
	if ( s_bEyeBound )
	{
		s_gl.BindFramebuffer( GL_FRAMEBUFFER, 0 );
		s_bEyeBound = false;
	}
	int w, h;
	RcVrWindowSize( w, h );
	gl.glViewport( 0, 0, w, h );
}

// B629: effects that copy the picture drawn so far (the water, the camera's viewfinder) did it from the window's size
// and straight from the eye. OpenGL refuses a copy from a multisampled framebuffer (GL_INVALID_OPERATION), so their
// textures kept what the window last showed (the loading screen, the game menu), and the water pass drew that over
// the whole view of each eye on every map with water
bool RcVR_EyeSize( int &w, int &h )
{
	if ( !s_bActive || !s_bEyeBound )
		return false;
	w = s_iEyeW;
	h = s_iEyeH;
	return true;
}

void RcVR_EyeTexSize( int &w, int &h )
{
	w = s_bActive ? s_iEyeW : 0;
	h = s_bActive ? s_iEyeH : 0;
}

void RcVR_EyeCopy( bool bStart )
{
	if ( !s_bActive || !s_bEyeBound || !s_iSamples )
		return;
	if ( bStart )
	{
		s_gl.BindFramebuffer( GL_READ_FRAMEBUFFER, s_rgMsFbo[ s_iBoundEye ] );
		s_gl.BindFramebuffer( GL_DRAW_FRAMEBUFFER, s_rgFbo[ s_iBoundEye ] );
		s_gl.BlitFramebuffer( 0, 0, s_iEyeW, s_iEyeH, 0, 0, s_iEyeW, s_iEyeH, GL_COLOR_BUFFER_BIT, GL_NEAREST );
		s_gl.BindFramebuffer( GL_READ_FRAMEBUFFER, s_rgFbo[ s_iBoundEye ] );
	}
	s_gl.BindFramebuffer( bStart ? GL_DRAW_FRAMEBUFFER : GL_FRAMEBUFFER, s_rgMsFbo[ s_iBoundEye ] );
}

static void ( *s_pfnPassEnd )( struct ref_params_s * );

// B536: a model's angles have the pitch the other way round from a view's (the studio renderer turns it,
// StudioModelRenderer.cpp StudioSetUpTransform; view.cpp V_CalcGunAngle gives the gun -pitch): the hands' view
// style angles as a model's
static void RcVrModelAngles( const RcVrHand_t &hand, cl_entity_t &ent )
{
	ent.angles[ 0 ] = -hand.angles[ 0 ];
	ent.angles[ 1 ] = hand.angles[ 1 ];
	ent.angles[ 2 ] = hand.angles[ 2 ];
	VectorCopy( ent.angles, ent.curstate.angles );
}

static void RcVrPlaceViewModel( void )
{
	cl_entity_t *view = gEngfuncs.GetViewModel();
	if ( !view || !s_rgHand[ s_iGun ].valid )
		return;
	VectorCopy( s_rgHand[ s_iGun ].pos, view->origin );
	RcVrModelAngles( s_rgHand[ s_iGun ], *view );

	// the second item (flashlight, lantern) in the other hand
	if ( g_iHeadShieldType_guess == 3 && s_rgHand[ !s_iGun ].valid )
	{
		VectorCopy( s_rgHand[ !s_iGun ].pos, g_HeadShieldEnt.origin );
		VectorCopy( s_rgHand[ !s_iGun ].pos, g_HeadShieldEnt.curstate.origin );
		RcVrModelAngles( s_rgHand[ !s_iGun ], g_HeadShieldEnt );
	}
}

// B534: GameUI (the game menu, its dialogs, the console) has the input. The engine then skips HUD_Redraw
// (cdll_int.c ClientDLL_HudRedraw), where the eyes give way to the window, and the menu would be drawn into the
// eye. GameUI.dll's own interface says it, as it tells the engine (vgui_intwrap2.cpp VGuiWrap2_IsGameUIVisible).
class IRcVrGameUI
{
public:
	virtual void	Destructor_( void ) = 0;	// IBaseInterface's virtual destructor
	virtual void	Initialize( void *factories, int count ) = 0;
	virtual void	Start( void *engineFuncs, int interfaceVersion, void *system ) = 0;
	virtual void	Shutdown( void ) = 0;
	virtual int		ActivateGameUI( void ) = 0;
	virtual int		ActivateDemoUI( void ) = 0;
	virtual int		HasExclusiveInput( void ) = 0;
};

static bool RcVrGameUIVisible( void )
{
	static IRcVrGameUI *s_pGameUI;
	if ( !s_pGameUI )
	{
		typedef void *( *RcCreateInterface_t )( const char *name, int *ret );
		HMODULE h = GetModuleHandleA( "GameUI.dll" );
		RcCreateInterface_t fn = h ? (RcCreateInterface_t)GetProcAddress( h, "CreateInterface" ) : NULL;
		if ( fn )
			s_pGameUI = (IRcVrGameUI *)fn( "GameUI007", NULL );
		if ( !s_pGameUI )
			return false;
	}
	return s_pGameUI->HasExclusiveInput() != 0;
}

static void RcVrEndEyes( void );

void RcVR_CalcRefdef( struct ref_params_s *pparams, void ( *pfnGame )( struct ref_params_s * ), int ( *pfnOwnView )( struct ref_params_s * ),
	void ( *pfnPassEnd )( struct ref_params_s * ) )
{
	s_pfnPassEnd = pfnPassEnd;
	if ( !pparams->nextView )
		s_iPass = 0;

	// no headset picture yet, or the game menu open (B534): the flat view, once, into the window, which the
	// headset shows on the menu panel with the menu over it
	// B633: on the VR menu's map the street stays round GameUI's windows: the eyes are drawn as always, and one more
	// pass, with nothing in it, gives the window back before GameUI draws (it draws after the engine's views)
	if ( !pparams->nextView )
		s_bFlatPass = RcVrMenu_Level() && RcVrGameUIVisible();
	if ( !RcVrMakeGL() || !RcVrHmdValid() || ( !pparams->nextView && !s_bFlatPass && RcVrGameUIVisible() ) )
	{
		s_bSecondEye = false;
		pparams->nextView = 0;
		pfnGame( pparams );
		pparams->nextView = 0;
		pparams->onlyClientDraw = 0;
		s_pfnPassEnd( pparams );
		return;
	}

	float origin[ 3 ], angles[ 3 ];

	switch ( s_iPass )
	{
	case 0:	// left eye: the game's view once a frame
	default:
	{
		s_bSecondEye = false;
		pparams->nextView = 0;
		pparams->onlyClientDraw = 0;
		pparams->hardware = 2;	// hw.dll V_RenderView (B517): no particle time after this view until the loop ends
		pfnGame( pparams );	// V_CalcNormalRefdef and the rest; sets nextView 1 if Cry of Fear wants a head shield pass
		// B636: what the left hand holds is drawn with the weapon (RcVR_DrawLeftItem), not in a pass of its own over all
		s_bShield = pparams->nextView != 0 && g_iHeadShieldType_guess != 3;
		s_bOwnView = pfnOwnView( pparams ) != 0;
		s_iWaterLevel = pparams->waterlevel;

		// the game's eye: own view without bob (the step smoothing kept), a camera as it is
		float eye[ 3 ];
		if ( s_bOwnView )
		{
			eye[ 0 ] = pparams->simorg[ 0 ] + pparams->viewheight[ 0 ];
			eye[ 1 ] = pparams->simorg[ 1 ] + pparams->viewheight[ 1 ];
			float z = pparams->simorg[ 2 ] + pparams->viewheight[ 2 ];
			float dz = z - s_flSmoothZ;
			if ( pparams->onground && dz > 0 && dz < 24 )
			{
				s_flSmoothZ += dz * ( pparams->frametime * 12 < 1 ? pparams->frametime * 12 : 1 );
				z = s_flSmoothZ;
			}
			else
				s_flSmoothZ = z;
			eye[ 2 ] = z;

			// crouching for real: the eye is a standing one over the floor (the game's ducked eye sits lower than a
			// real crouch, and its hull changes halfway through the duck), and the head's own drop lowers it
			if ( s_bPhysCrouch )
			{
				// B539: in the air the feet are the ducked hull's bottom (the duck is at once there), not the floor
				// 80 units under it, or a jump or a fall left the view on the ground
				if ( pparams->onground )
				{
					float down[ 3 ] = { pparams->simorg[ 0 ], pparams->simorg[ 1 ], pparams->simorg[ 2 ] - 80 };
					pmtrace_t *tr = gEngfuncs.PM_TraceLine( pparams->simorg, down, PM_TRACELINE_PHYSENTSONLY, 2, -1 );
					s_flFeetZ = tr->fraction < 1 ? tr->endpos[ 2 ] : pparams->simorg[ 2 ] - 18;
				}
				else
					s_flFeetZ = pparams->simorg[ 2 ] - 18;
				eye[ 2 ] = s_flFeetZ + 64;
			}
		}
		else
			VectorCopy( pparams->vieworg, eye );
		VectorCopy( eye, s_rgGameEye );

		// a camera turns the world by its own yaw, from the head's direction when it began
		float yaw = s_flTurnYaw;
		if ( !s_bOwnView )
			s_bBodyOrg = false;
		if ( !s_bOwnView )
		{
			// the camera's yaw follows its turns (the wheelchair, moving cameras); the head looks round in it
			if ( !s_bWasCamera )
				s_flCamHmdYaw = RcVrHmdYaw();
			yaw = pparams->viewangles[ 1 ] - s_flCamHmdYaw;
		}
		else if ( s_bWasCamera )
		{
			// back to the player: the head looks where the player looks
			float ang[ 3 ];
			gEngfuncs.GetViewAngles( ang );
			s_flTurnYaw = ang[ 1 ] - RcVrHmdYaw();
			yaw = s_flTurnYaw;
			// and the body is under it (the scene may have put the player anywhere)
			const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
			s_rgRef[ 0 ] = hmd.m[ 0 ][ 3 ];
			s_rgRef[ 2 ] = hmd.m[ 2 ][ 3 ];
		}
		s_bWasCamera = !s_bOwnView;

		// B635: what the body walked to come under the head comes off the head's offset, so the view stays still while
		// the body moves under it; what the stick walked moves the view with it
		if ( s_bOwnView )
		{
			float d[ 2 ] = { pparams->simorg[ 0 ] - s_rgBodyOrg[ 0 ], pparams->simorg[ 1 ] - s_rgBodyOrg[ 1 ] };
			if ( s_bBodyOrg && gEngfuncs.GetClientTime() < s_flFollowUntil && fabsf( d[ 0 ] ) < 64 && fabsf( d[ 1 ] ) < 64 )
			{
				d[ 0 ] *= s_flFollowShare;
				d[ 1 ] *= s_flFollowShare;
				RcVrShiftRef( d );
			}
			s_rgBodyOrg[ 0 ] = pparams->simorg[ 0 ];
			s_rgBodyOrg[ 1 ] = pparams->simorg[ 1 ];
			s_bBodyOrg = true;
		}

		RcVrUpdateBody( eye, yaw, s_bOwnView );
		if ( s_bOwnView )
			RcVrPlaceViewModel();

		s_bEyesDrawn = true;
		RcVrEye( 0, origin, angles );
		VectorCopy( origin, pparams->vieworg );
		VectorCopy( angles, pparams->viewangles );
		VectorCopy( origin, v_origin );
		VectorCopy( angles, v_angles );
		RcVrBindEye( 0 );
		pparams->viewport[ 0 ] = 0;
		pparams->viewport[ 1 ] = 0;
		pparams->viewport[ 2 ] = s_iEyeW;
		pparams->viewport[ 3 ] = s_iEyeH;
		gl.glClearColor( 0, 0, 0, 1 );
		gl.glClear( GL_COLOR_BUFFER_BIT );
		s_pfnPassEnd( pparams );

		pparams->nextView = 1;
		s_iPass = s_bShield ? 1 : 2;
		break;
	}

	case 1:	// left eye's head shield
		pparams->onlyClientDraw = 1;
		g_DrawHeadShied = 1;
		s_pfnPassEnd( pparams );
		pparams->nextView = 1;
		s_iPass = 2;
		break;

	case 2:	// right eye
		s_bSecondEye = true;
		g_DrawHeadShied = 0;
		pparams->onlyClientDraw = 0;
		RcVrEye( 1, origin, angles );
		VectorCopy( origin, pparams->vieworg );
		VectorCopy( angles, pparams->viewangles );
		VectorCopy( origin, v_origin );
		VectorCopy( angles, v_angles );
		RcVrBindEye( 1 );
		gl.glClearColor( 0, 0, 0, 1 );
		gl.glClear( GL_COLOR_BUFFER_BIT );
		s_pfnPassEnd( pparams );
		pparams->nextView = s_bShield || s_bFlatPass ? 1 : 0;
		s_iPass = s_bShield ? 3 : 5;
		break;

	case 3:	// right eye's head shield
		pparams->onlyClientDraw = 1;
		g_DrawHeadShied = 1;
		s_pfnPassEnd( pparams );
		pparams->nextView = s_bFlatPass ? 1 : 0;
		s_iPass = 5;
		break;

	case 5:	// B633: the window for GameUI
		s_bNullPass = true;
		pparams->onlyClientDraw = 1;
		g_DrawHeadShied = 1;
		RcVrEndEyes();
		RcVrWindowSize( pparams->viewport[ 2 ], pparams->viewport[ 3 ] );
		s_pfnPassEnd( pparams );
		pparams->nextView = 0;
		s_iPass = 4;
		break;
	}
}

bool RcVR_NullPass( void )
{
	return s_bNullPass;
}

// the engine's last fade went to the right eye only (hw.dll V_RenderView ends with R_PolyBlend): the left eye gets
// the same once more, as each picture of the flat game gets it twice
static void RcVrFadeLeftEye( void )
{
	screenfade_t sf;
	gEngfuncs.pfnGetScreenFade( &sf );
	float t = gEngfuncs.GetClientTime();
	int alpha;
	if ( t > sf.fadeReset && t > sf.fadeEnd && !( sf.fadeFlags & FFADE_STAYOUT ) )
		return;
	if ( sf.fadeFlags & FFADE_STAYOUT )
	{
		if ( ( sf.fadeFlags & FFADE_OUT ) && sf.fadeTotalEnd > t )
			alpha = (int)( sf.fadealpha + sf.fadeSpeed * ( sf.fadeTotalEnd - t ) );
		else
			alpha = sf.fadealpha;
	}
	else if ( sf.fadeFlags & FFADE_OUT )
		alpha = (int)( sf.fadealpha + sf.fadeSpeed * ( sf.fadeEnd - t ) );
	else
		alpha = (int)( sf.fadeSpeed * ( sf.fadeEnd - t ) );
	if ( alpha > sf.fadealpha )
		alpha = sf.fadealpha;
	if ( alpha <= 0 )
		return;

	s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_rgFbo[ 0 ] );
	gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glOrtho( 0, 1, 1, 0, -1, 1 );
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glPushAttrib( GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT );
	gl.glDisable( GL_TEXTURE_2D );
	gl.glDisable( GL_DEPTH_TEST );
	gl.glDisable( GL_ALPHA_TEST );
	gl.glDisable( GL_CULL_FACE );
	gl.glEnable( GL_BLEND );
	if ( sf.fadeFlags & FFADE_MODULATE )
	{
		gl.glBlendFunc( GL_ZERO, GL_SRC_COLOR );
		gl.glColor4f( ( sf.fader * alpha + ( 255 - alpha ) * 255 ) / 65280.0f, ( sf.fadeg * alpha + ( 255 - alpha ) * 255 ) / 65280.0f,
			( sf.fadeb * alpha + ( 255 - alpha ) * 255 ) / 65280.0f, 1 );
	}
	else
	{
		gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
		gl.glColor4f( sf.fader / 255.0f, sf.fadeg / 255.0f, sf.fadeb / 255.0f, alpha / 255.0f );
	}
	gl.glBegin( GL_QUADS );
	gl.glVertex3f( 0, 0, 0 );
	gl.glVertex3f( 0, 1, 0 );
	gl.glVertex3f( 1, 1, 0 );
	gl.glVertex3f( 1, 0, 0 );
	gl.glEnd();
	gl.glPopAttrib();
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPopMatrix();
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPopMatrix();
}

// Cry of Fear's grayscale (the black and white scenes, grey fades, the TV frame) on each eye, as ApplyPostEffects
// (gl_postprocess.cpp) puts it on the window's picture in flat play: the eye copied into a texture and drawn back
// in grey with the game's own factor, before the HUD
float GetGrayscaleFactor( void );	// gl_postprocess.cpp
static GLuint	s_texGray, s_iGrayProgram;
static int		s_iGrayTex, s_iGrayAmount, s_iGrayState;

static const char *s_pszGrayFragment =
	"uniform sampler2D tex; uniform float amount;\n"
	"void main() {\n"
	"  vec3 c = texture2D( tex, gl_TexCoord[0].xy ).rgb;\n"
	"  float l = dot( c, vec3( 0.32, 0.59, 0.09 ) );\n"
	"  gl_FragColor = vec4( l, l, l, amount );\n"
	"}\n";

static void RcVrGrayEyes( void )
{
	cvar_t *pPost = gEngfuncs.pfnGetCvarPointer( "gl_posteffects" );
	if ( pPost && !pPost->value )
		return;
	float amount = GetGrayscaleFactor();
	if ( amount <= 0 || amount > 1 )
		return;

	if ( !s_iGrayState )
	{
		s_iGrayState = -1;
		if ( RcGlslInit() )
		{
			static const int rgIndex[] = { 0 };
			static const char *rgName[] = { NULL };
			s_iGrayProgram = RcGlslProgram( "vr grayscale", s_pszVrVertex, s_pszGrayFragment, rgIndex, rgName );
			if ( s_iGrayProgram )
			{
				s_iGrayTex = rcgl.glGetUniformLocation( s_iGrayProgram, "tex" );
				s_iGrayAmount = rcgl.glGetUniformLocation( s_iGrayProgram, "amount" );
				GLint iOld = 0;
				gl.glGetIntegerv( GL_TEXTURE_BINDING_2D, &iOld );
				s_texGray = RcVrTexName();
				gl.glBindTexture( GL_TEXTURE_2D, s_texGray );
				gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
				gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
				gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
				gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
				gl.glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, s_iEyeW, s_iEyeH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
				gl.glBindTexture( GL_TEXTURE_2D, iOld );
				s_iGrayState = 1;
			}
		}
	}
	if ( s_iGrayState < 0 )
		return;

	GLint iTex = 0, iProgram = 0;
	gl.glGetIntegerv( GL_TEXTURE_BINDING_2D, &iTex );
	gl.glGetIntegerv( GL_CURRENT_PROGRAM, &iProgram );
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glOrtho( 0, 1, 0, 1, -1, 1 );
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glPushAttrib( GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT | GL_TEXTURE_BIT );
	gl.glDisable( GL_DEPTH_TEST );
	gl.glDepthMask( GL_FALSE );
	gl.glDisable( GL_ALPHA_TEST );
	gl.glDisable( GL_CULL_FACE );
	gl.glDisable( GL_FOG );
	if ( s_gl.ActiveTexture )
		s_gl.ActiveTexture( GL_TEXTURE0 );	// glPopAttrib (GL_TEXTURE_BIT) puts the active unit back
	gl.glEnable( GL_TEXTURE_2D );
	gl.glEnable( GL_BLEND );
	gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
	gl.glBindTexture( GL_TEXTURE_2D, s_texGray );
	rcgl.glUseProgram( s_iGrayProgram );
	rcgl.glUniform1i( s_iGrayTex, 0 );
	rcgl.glUniform1f( s_iGrayAmount, amount );
	for ( int e = 0; e < 2; e++ )
	{
		s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_rgFbo[ e ] );
		gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );
		gl.glCopyTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, 0, 0, s_iEyeW, s_iEyeH );
		gl.glBegin( GL_QUADS );
		gl.glTexCoord2f( 0, 0 ); gl.glVertex3f( 0, 0, 0 );
		gl.glTexCoord2f( 1, 0 ); gl.glVertex3f( 1, 0, 0 );
		gl.glTexCoord2f( 1, 1 ); gl.glVertex3f( 1, 1, 0 );
		gl.glTexCoord2f( 0, 1 ); gl.glVertex3f( 0, 1, 0 );
		gl.glEnd();
	}
	rcgl.glUseProgram( iProgram );
	gl.glPopAttrib();
	gl.glBindTexture( GL_TEXTURE_2D, iTex );
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPopMatrix();
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPopMatrix();
}

// the eyes are drawn: their last effects, then the window, black, for the 2D
static void RcVrEndEyes( void )
{
	if ( !s_bEyeBound )
		return;
	RcVrResolve();
	RcVrFadeLeftEye();
	RcVrGrayEyes();
	RcVrUnbindEye();

	// the window holds only the 2D from here: black where nothing is drawn
	gl.glClearColor( 0, 0, 0, 0 );
	gl.glClear( GL_COLOR_BUFFER_BIT );
}

void RcVR_HudRedrawStart( void )
{
	if ( !s_bActive )
		return;
	s_bSecondEye = false;
	g_DrawHeadShied = 0;
	RcVrEndEyes();
}

float RcVR_CullFov( void )
{
	// the engine culls with this horizontal field of view and the window's shape: wide enough for an eye
	float h = 0, v = 0;
	for ( int e = 0; e < 2; e++ )
	{
		h = max( h, max( fabsf( s_rgTan[ e ][ 0 ] ), fabsf( s_rgTan[ e ][ 1 ] ) ) );
		v = max( v, max( fabsf( s_rgTan[ e ][ 2 ] ), fabsf( s_rgTan[ e ][ 3 ] ) ) );
	}
	int winW, winH;
	RcVrWindowSize( winW, winH );
	float aspect = (float)winW / winH;
	float t = max( h, v * aspect ) * 1.1f;
	float fov = 2 * atanf( t ) * 180 / RCVR_PI;
	return fov > 170 ? 170 : fov;
}

float RcVR_CullViewsize( void )
{
	float h = 0, v = 0;
	for ( int e = 0; e < 2; e++ )
	{
		h = max( h, max( fabsf( s_rgTan[ e ][ 0 ] ), fabsf( s_rgTan[ e ][ 1 ] ) ) );
		v = max( v, max( fabsf( s_rgTan[ e ][ 2 ] ), fabsf( s_rgTan[ e ][ 3 ] ) ) );
	}
	float fh = 2 * atanf( h * 1.1f ) * 180 / RCVR_PI, fv = 2 * atanf( v * 1.1f ) * 180 / RCVR_PI;
	float size = max( fh, fv / 0.75f );
	return size > 170 ? 170 : size;
}

// ------------------------------------------------------------------------------------------------------------
// the hands and what they hold (rc_vrhands.cpp; StudioModelRenderer.cpp, gl_studiomodel.cpp)

extern engine_studio_api_t IEngineStudio;
extern int iDoctorMode_guess;
static const RcVrMagGun_t	*RcVrMagMode( void );
static cl_entity_t			s_rgHandEnt[ 2 ];		// the left and the right hand: models/weapons/v_actions.mdl
static struct cl_entity_s	*s_pScaledEnt;			// the last model whose bones were scaled
static float				s_flBoneScale = 1;
static float				s_rgDepthRange[ 2 ] = { 0, 1 };	// the depth range of the hands and the world

static studiohdr_t *RcVrStudio( struct model_s *mod )
{
	return mod && mod->type == mod_studio ? (studiohdr_t *)IEngineStudio.Mod_Extradata( mod ) : NULL;
}

// the player's hands show: in his own view, on the VR menu's map (B633), whose view is a camera's, and before a lock's
// panel in another one (B650: the fuse box)
static bool RcVrHandsOn( void )
{
	return s_bOwnView || RcVrMenu_Level() || s_Object.kind != RCVP_NONE;
}

// the fingers follow the trigger and the grip, and a finger lifted off its button straightens
static void RcVrFingers( void )
{
	static DWORD s_dwLast;
	DWORD now = GetTickCount();
	float t = ( now - s_dwLast ) * 0.015f;
	s_dwLast = now;
	if ( t > 1 ) t = 1;
	static bool s_bTouch;	// the controllers say what is touched
	for ( int h = 0; h < 2; h++ )
	{
		RcVrHand_t &hand = s_rgHand[ h ];
		const vr::VRControllerState_t &st = hand.state;
		const uint64_t thumbs = vr::ButtonMaskFromId( vr::k_EButton_A ) | vr::ButtonMaskFromId( vr::k_EButton_ApplicationMenu ) |
			vr::ButtonMaskFromId( vr::k_EButton_SteamVR_Touchpad );
		s_bTouch |= st.ulButtonTouched != 0;
		float grip = st.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_Grip ) ? 1.0f : st.rAxis[ 2 ].x;
		float trigger = st.rAxis[ 1 ].x;
		bool bOn = !s_bTouch || trigger > 0.01f || ( st.ulButtonTouched & vr::ButtonMaskFromId( vr::k_EButton_SteamVR_Trigger ) );
		float want[ 3 ] = { bOn ? 0.35f + 0.65f * trigger : 0.05f, 0.3f + 0.7f * grip, !s_bTouch ? 0.4f : st.ulButtonTouched & thumbs ? 0.75f : 0.1f };
		hand.trigger += ( want[ 0 ] - hand.trigger ) * t;
		hand.grip += ( want[ 1 ] - hand.grip ) * t;
		hand.thumb += ( want[ 2 ] - hand.thumb ) * t;
	}
}

static void RcVrPoses( RcVrHandPose_t *pose )
{
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrHand_t &hand = s_rgHand[ h ];
		pose[ h ].valid = hand.valid;
		memcpy( pose[ h ].pos, hand.pos, sizeof( hand.pos ) );
		memcpy( pose[ h ].fwd, hand.fwd, sizeof( hand.fwd ) );
		memcpy( pose[ h ].right, hand.right, sizeof( hand.right ) );
		memcpy( pose[ h ].up, hand.up, sizeof( hand.up ) );
		pose[ h ].handle = RcVrHandleAngle();
		pose[ h ].trigger = hand.trigger;
		pose[ h ].grip = hand.grip;
		pose[ h ].thumb = hand.thumb;
		pose[ h ].bPoint = s_Object.kind != RCVP_NONE;
	}
}

// B648: the padlock of the level, which is in a dark room of its own, before the player. The server sends it to who has it open
static cl_entity_t s_PadEnt;
static void RcVrPadlock( void )
{
	s_PadEnt.model = NULL;
	if ( s_Object.kind != RCVP_PADLOCK || !RcVrHmdValid() )
		return;
	const cl_entity_t *pad = NULL;
	for ( int i = 1; i < 2048; i++ )
	{
		cl_entity_t *e = gEngfuncs.GetEntityByIndex( i );
		if ( e && e->model && !strcmp( e->model->name, "models/items/padlock.mdl" ) && ( !pad || e->curstate.messagenum > pad->curstate.messagenum ) )
			pad = e;
	}
	if ( !pad )
		return;
	s_PadEnt = *pad;
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float t[ 3 ], g[ 3 ], f[ 3 ] = { s_rgKeysPose[ 0 ][ 2 ], s_rgKeysPose[ 1 ][ 2 ], s_rgKeysPose[ 2 ][ 2 ] };
	for ( int i = 0; i < 3; i++ )
		t[ i ] = s_rgKeysPose[ i ][ 3 ] - hmd.m[ i ][ 3 ] + ( s_rgKeysPose[ i ][ 1 ] * RCVK_PAD_DIALS - f[ i ] * RCVK_PAD_FRONT ) * RCVK_PAD_UNIT;
	RcVrDirToGame( t, g, s_flBaseYaw );
	for ( int i = 0; i < 3; i++ )
		s_PadEnt.origin[ i ] = s_rgHeadGame[ i ] + g[ i ] * rc_vr_scale->value;
	RcVrDirToGame( f, g, s_flBaseYaw );
	s_PadEnt.angles[ 0 ] = asinf( g[ 2 ] ) * 180 / RCVR_PI;
	s_PadEnt.angles[ 1 ] = atan2f( g[ 1 ], g[ 0 ] ) * 180 / RCVR_PI;
	s_PadEnt.angles[ 2 ] = 0;
	VectorCopy( s_PadEnt.origin, s_PadEnt.curstate.origin );
	VectorCopy( s_PadEnt.angles, s_PadEnt.curstate.angles );
	s_PadEnt.curstate.scale = RCVK_PAD_UNIT * rc_vr_scale->value;
	s_PadEnt.curstate.movetype = MOVETYPE_NONE;
	if ( !gEngfuncs.CL_CreateVisibleEntity( ET_NORMAL, &s_PadEnt ) )
		s_PadEnt.model = NULL;
}

void RcVR_CreateEntities( void )
{
	s_rgHandEnt[ 0 ].model = s_rgHandEnt[ 1 ].model = NULL;
	if ( !s_bActive )
		return;
	RcVrPadlock();

	// what the hands hold this frame: the weapon model, and the second thing of a dual weapon in the other one
	const bool bOn = RcVrHandsOn() && RcVrHmdValid();
	const bool bWeapons = bOn && !( gHUD.m_iHideHUDDisplay & HIDEHUD_WEAPONS );
	cl_entity_t *view = gEngfuncs.GetViewModel();
	studiohdr_t *hdr = bWeapons && view ? RcVrStudio( view->model ) : NULL;
	studiohdr_t *hdr2 = bWeapons && g_iHeadShieldType_guess == 3 ? RcVrStudio( g_HeadShieldEnt.model ) : NULL;
	RcVrKeepHands( hdr ? view->model->name : "", hdr2 ? g_HeadShieldEnt.model->name : "" );
	RcVrHands_Held( s_iGun, hdr, hdr ? view->model->name : NULL, hdr ? view->curstate.sequence : 0 );
	const RcVrMagGun_t *gun = hdr ? RcVrMagMode() : NULL;
	if ( gun && gun->kind == RCVG_CYLINDER )
		view->curstate.body = gun->clip;	// B641: every round is there, and rc_vrhands.cpp leaves out the ones that are not
	RcVrHands_Held( !s_iGun, hdr2, hdr2 ? g_HeadShieldEnt.model->name : NULL, hdr2 ? g_HeadShieldEnt.curstate.sequence : 0 );
	if ( !bOn )
		return;
	RcVrFingers();

	static struct { struct model_s *mod; int index; } s_rgHands[ 2 ];	// Simon's, the doctor's
	static const char *s_pszHands[ 2 ] = { "models/weapons/v_actions.mdl", "models/weapons/v_actions_doctor.mdl" };
	int d = iDoctorMode_guess ? 1 : 0;
	if ( !s_rgHands[ d ].mod )
		s_rgHands[ d ].mod = gEngfuncs.CL_LoadModel( s_pszHands[ d ], &s_rgHands[ d ].index );
	hdr = RcVrStudio( s_rgHands[ d ].mod );
	if ( !hdr )
		return;
	RcVrHands_Model( hdr, s_pszHands[ d ] );
	for ( int h = 0; h < 2; h++ )
	{
		if ( !s_rgHand[ h ].valid || ( h != s_iGun && !rc_vr_lefthand->value ) )
			continue;
		cl_entity_t &ent = s_rgHandEnt[ h ];
		memset( &ent, 0, sizeof( ent ) );
		ent.model = s_rgHands[ d ].mod;
		ent.curstate.modelindex = s_rgHands[ d ].index;
		ent.curstate.scale = 1;
		ent.curstate.rendermode = kRenderNormal;
		ent.curstate.renderamt = 255;
		ent.curstate.movetype = MOVETYPE_NONE;
		VectorCopy( s_rgHand[ h ].pos, ent.origin );
		VectorCopy( s_rgHand[ h ].pos, ent.curstate.origin );
		RcVrModelAngles( s_rgHand[ h ], ent );
		if ( !gEngfuncs.CL_CreateVisibleEntity( ET_NORMAL, &ent ) )
			ent.model = NULL;
	}
}

bool RcVR_HandOffset( float *off )
{
	if ( !s_bActive || !s_bHandShots )
		return false;
	off[ 0 ] = s_rgHandOffset[ 0 ];
	off[ 1 ] = s_rgHandOffset[ 1 ];
	off[ 2 ] = s_rgHandOffset[ 2 ];
	return true;
}

bool RcVR_IsHand( struct cl_entity_s *ent )
{
	return s_bActive && ( ent == &s_rgHandEnt[ 0 ] || ent == &s_rgHandEnt[ 1 ] );
}

bool RcVR_NoGunSound( const struct cl_entity_s *ent, const char *psz )
{
	return s_bActive && s_bMagWorks && ent == gEngfuncs.GetViewModel() && RcVrMagMode() && ( strstr( psz, "/pump_" ) || strstr( psz, "/rifle_cock" ) );
}

bool RcVR_NoEvents( struct cl_entity_s *ent )
{
	return s_bSecondEye || RcVR_IsHand( ent );
}

// the hand a model is in, -1 for every other model
static int RcVrHandOf( struct cl_entity_s *ent )
{
	int h = ent == &s_rgHandEnt[ 1 ] ? 1 : ent == &s_rgHandEnt[ 0 ] ? 0 : ent == gEngfuncs.GetViewModel() ? s_iGun :
		ent == &g_HeadShieldEnt && g_iHeadShieldType_guess == 3 ? !s_iGun : -1;
	return h >= 0 && s_bActive && RcVrHandsOn() && s_rgHand[ h ].valid ? h : -1;
}

float RcVR_BoneScale( struct cl_entity_s *ent )
{
	return ( s_bActive && ent && ent == s_pScaledEnt ) ? s_flBoneScale : 1.0f;
}

int RcVR_Meshes( struct cl_entity_s *ent )
{
	if ( RcVR_IsHand( ent ) )
		return RCVR_MESH_HANDS;
	int h = s_bActive ? RcVrHandOf( ent ) : -1;
	if ( h >= 0 && s_Object.kind != RCVP_NONE )
		return RCVR_MESH_NONE;	// B645: both hands are free for the lock
	return h >= 0 && RcVrHands_HasHands( h ) ? RCVR_MESH_WEAPON : RCVR_MESH_ALL;
}

bool RcVR_SkipMesh( int iMeshes, void *pStudioHeader, const void *pSubModel, const void *pMesh, const char *texture )
{
	if ( iMeshes == RCVR_MESH_NONE )
		return true;
	return RcVrHands_IsHandMesh( (studiohdr_t *)pStudioHeader, (const mstudiomodel_t *)pSubModel, (const mstudiomesh_t *)pMesh, texture ) != ( iMeshes == RCVR_MESH_HANDS );
}

void RcVR_AdjustBones( struct cl_entity_s *ent, void *pStudioHeader, float ( *bonetransform )[ 128 ][ 3 ][ 4 ], float ( *lighttransform )[ 128 ][ 3 ][ 4 ] )
{
	s_pScaledEnt = NULL;
	if ( !s_bActive || !pStudioHeader || !bonetransform )
		return;
	int h = RcVrHandOf( ent );
	if ( h < 0 )
	{
		// B641: the game's empty cases are 6 to 16 cm long, to be seen on a flat screen
		if ( ent && ent->model && strstr( ent->model->name, "shell.mdl" ) )
		{
			s_pScaledEnt = ent;
			s_flBoneScale = 0.42f;
			for ( int b = 0; b < ( (studiohdr_t *)pStudioHeader )->numbones; b++ )
			{
				for ( int i = 0; i < 3; i++ )
				{
					float ( &m )[ 4 ] = ( *bonetransform )[ b ][ i ];
					m[ 0 ] *= s_flBoneScale; m[ 1 ] *= s_flBoneScale; m[ 2 ] *= s_flBoneScale;
					m[ 3 ] = ent->origin[ i ] + ( m[ 3 ] - ent->origin[ i ] ) * s_flBoneScale;
					if ( lighttransform )
						( *lighttransform )[ b ][ i ][ 3 ] = m[ 3 ];
				}
			}
		}
		return;
	}
	RcVrHandPose_t pose[ 2 ];
	RcVrPoses( pose );
	studiohdr_t *hdr = (studiohdr_t *)pStudioHeader;
	if ( RcVR_IsHand( ent ) ? RcVrHands_HandBones( h, hdr, bonetransform, lighttransform, pose, s_bTwoHand, !rc_vr_hidearms->value, RcVrPalm(), s_flBoneScale )
		: RcVrHands_ItemBones( h, hdr, bonetransform, lighttransform, pose, RcVrPalm(), s_flBoneScale ) )
		s_pScaledEnt = ent;
}

// the engine squeezes the weapon model into the front of the depth buffer, over everything: with two eyes a gun behind
// the other hand or inside a wall has to look it, so it gets the range the hands were drawn with
//
// B647: before a lock's panel the hands are at the front of it instead: the panel is drawn there too, so that it is behind
// the hands and before everything else (the computer's keyboard would be in the table)
#define RCVR_FRONT	0.25f
void RcVR_ModelDepth( struct cl_entity_s *ent, bool bAfter )
{
	if ( RcVR_IsHand( ent ) || ent == &s_PadEnt )
	{
		if ( !bAfter )
			gl.glGetFloatv( GL_DEPTH_RANGE, s_rgDepthRange );
		if ( s_Object.kind != RCVP_NONE )
			gl.glDepthRange( s_rgDepthRange[ 0 ], bAfter ? s_rgDepthRange[ 1 ] : s_rgDepthRange[ 0 ] + ( s_rgDepthRange[ 1 ] - s_rgDepthRange[ 0 ] ) * RCVR_FRONT );
	}
	else if ( bAfter )
		return;
	else if ( s_bActive && ent == gEngfuncs.GetViewModel() )
		gl.glDepthRange( s_rgDepthRange[ 0 ], s_rgDepthRange[ 1 ] );
}

bool RcVR_LeftItem( void )
{
	return s_bActive && g_iHeadShieldType_guess == 3;
}

// ------------------------------------------------------------------------------------------------------------
// input (input.cpp CL_CreateMove)

static bool RcVrPressed( const RcVrHand_t &h, vr::EVRButtonId id )
{
	return ( h.state.ulButtonPressed & vr::ButtonMaskFromId( id ) ) != 0;
}

static bool RcVrWasPressed( const RcVrHand_t &h, vr::EVRButtonId id )
{
	return ( h.old.ulButtonPressed & vr::ButtonMaskFromId( id ) ) != 0;
}

static void RcVrButton( int b, bool down )
{
	if ( down == s_rgButtonDown[ b ] )
		return;
	s_rgButtonDown[ b ] = down;
	char cmd[ 32 ];
	_snprintf( cmd, sizeof( cmd ), "%c%s\n", down ? '+' : '-', s_rgActions[ b ].cmd + 1 );
	cmd[ sizeof( cmd ) - 1 ] = 0;
	gEngfuncs.pfnClientCmd( cmd );
}

static void RcVrReleaseButtons( void )
{
	for ( int b = 0; b < RCVB_COUNT; b++ )
		RcVrButton( b, false );
	s_rgbGripped[ 0 ] = s_rgbGripped[ 1 ] = false;	// a grip opened over a menu lets nothing fall
	s_flNextHeld = 0;
	// a control still held when the game takes over again is no new press
	for ( int c = 0; c < RCVC_COUNT; c++ )
		s_rgCtlDown[ c ] = true;
}

// B637: the controls' actions, for the game, the VR menu's Controls page (rc_rml.cpp) and the hints (hud.cpp)
int RcVR_Bind( int c )
{
	const char *psz = s_rgpBind[ c ] ? s_rgpBind[ c ]->string : s_rgControls[ c ].action;
	for ( int b = 0; b < RCVB_COUNT; b++ )
	{
		if ( !_stricmp( psz, s_rgActions[ b ].id ) )
			return b;
	}
	return RCVB_NONE;
}

// B638: what a control does now: the triggers' actions go with the weapon, so its own trigger fires it in either hand
static int RcVrBindNow( int c )
{
	if ( !s_iGun )
		c = c == RCVC_LT ? RCVC_RT : c == RCVC_RT ? RCVC_LT : c;
	return RcVR_Bind( c );
}

// the hand that points at menus
static int RcVrMainHand( void )
{
	return rc_vr_mainhand->value ? 1 : 0;
}

const char *RcVR_ControlId( int c )
{
	return c >= 0 && c < RCVC_COUNT ? s_rgControls[ c ].id : NULL;
}

const char *RcVR_ActionId( int b )
{
	return b >= 0 && b < RCVB_COUNT ? s_rgActions[ b ].id : NULL;
}

const char *RcVR_ActionTitle( int b )
{
	return b >= 0 && b < RCVB_COUNT ? s_rgActions[ b ].title : "";
}

void RcVR_SetBind( const char *pszControl, const char *pszAction )
{
	for ( int c = 0; c < RCVC_COUNT; c++ )
	{
		if ( pszControl && strcmp( pszControl, s_rgControls[ c ].id ) )
			continue;
		for ( int b = 0; b < RCVB_COUNT; b++ )
		{
			if ( strcmp( pszAction ? pszAction : s_rgControls[ c ].action, s_rgActions[ b ].id ) )
				continue;
			char cmd[ 64 ];
			_snprintf( cmd, sizeof( cmd ), "rc_vr_bind_%s %s\n", s_rgControls[ c ].id, s_rgActions[ b ].id );
			cmd[ sizeof( cmd ) - 1 ] = 0;
			gEngfuncs.pfnClientCmd( cmd );
		}
	}
}

const char *RcVR_KeyName( const char *pszCommand )
{
	if ( !s_bActive || !pszCommand )
		return NULL;
	static const char *rgWalk[] = { "+forward", "+back", "+moveleft", "+moveright" };
	for ( int i = 0; i < 4; i++ )
	{
		if ( !_stricmp( pszCommand, rgWalk[ i ] ) )
			return "LEFT STICK";
	}
	for ( int c = 0; c < RCVC_COUNT; c++ )
	{
		if ( !_stricmp( pszCommand, s_rgActions[ RcVrBindNow( c ) ].cmd ) || !_stricmp( pszCommand, s_rgActions[ RcVrBindNow( c ) ].id ) )
			return s_rgControls[ c ].name;
	}
	return NULL;
}

static void RcVrKey( WPARAM vk )
{
	if ( !s_hWnd )
		return;
	// the engine reads the scan code (bits 16 to 23), not the virtual key
	LPARAM scan = (LPARAM)( MapVirtualKeyA( (UINT)vk, 0 ) & 0xFF ) << 16;
	PostMessageA( s_hWnd, WM_KEYDOWN, vk, scan | 1 );
	PostMessageA( s_hWnd, WM_KEYUP, vk, scan | 1 | ( 1u << 30 ) | ( 1u << 31 ) );
}

static void RcVrPollEvents( void )
{
	vr::VREvent_t ev;
	while ( s_pSystem->PollNextEvent( &ev, sizeof( ev ) ) )
	{
		if ( ev.eventType == vr::VREvent_Quit )
		{
			// SteamVR is closing: the game goes on flat (no call reaches the runtime after this)
			gEngfuncs.Con_Printf( "ReCoF VR: SteamVR is closing; the game goes on flat\n" );
			s_pSystem->AcknowledgeQuit_Exiting();
			RcVrReleaseButtons();
			RcVrUnbindEye();
			s_bActive = false;
			s_bSecondEye = false;
			s_pfnShutdown();
			return;
		}
	}
}

static bool RcVrControl( int c, const vr::VRControllerState_t &l, const vr::VRControllerState_t &r )
{
	const vr::VRControllerState_t &st = c >= RCVC_RT ? r : l;
	switch ( c )
	{
	case RCVC_LT: case RCVC_RT:
		return st.rAxis[ 1 ].x > 0.6f;
	case RCVC_LG: case RCVC_RG:
		return ( st.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_Grip ) ) != 0;
	case RCVC_X: case RCVC_A:
		return ( st.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_A ) ) != 0;
	case RCVC_Y: case RCVC_B:
		return ( st.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_ApplicationMenu ) ) != 0;
	case RCVC_LS: case RCVC_RS:
		return ( st.ulButtonPressed & vr::ButtonMaskFromId( vr::k_EButton_SteamVR_Touchpad ) ) != 0;
	}
	// the right stick up or down, not while it turns
	return fabsf( st.rAxis[ 0 ].x ) < 0.5f && ( c == RCVC_RU ? st.rAxis[ 0 ].y > 0.75f : st.rAxis[ 0 ].y < -0.75f );
}

static bool s_bInputThisFrame;	// CL_CreateMove read the controllers this frame

static void RcVrReadControllers( void )
{
	for ( int h = 0; h < 2; h++ )
	{
		RcVrHand_t &hand = s_rgHand[ h ];
		hand.old = hand.state;
		vr::TrackedDeviceIndex_t idx = s_pSystem->GetTrackedDeviceIndexForControllerRole( h ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand );
		if ( idx == vr::k_unTrackedDeviceIndexInvalid || !s_pSystem->GetControllerState( idx, &hand.state, sizeof( hand.state ) ) )
			memset( &hand.state, 0, sizeof( hand.state ) );
	}
	s_bInputThisFrame = true;
}

// B538: a button still held when the pointer and the game swap (a menu or a panel opens or closes) counts only
// once it was let go: X closed the inventory and, still down in the game a frame later, opened it again (input.cpp
// IN_InventoryDown); the trigger that clicked a menu's last button fired the gun
static uint64_t	s_rgulHeld[ 2 ];
static bool		s_rgbTriggerHeld[ 2 ];
static int		s_iHeldMode = -1;	// 1 pointer, 0 game

static void RcVrHoldMask( bool bPointer )
{
	bool bSwap = s_iHeldMode != ( bPointer ? 1 : 0 );
	s_iHeldMode = bPointer ? 1 : 0;
	for ( int h = 0; h < 2; h++ )
	{
		vr::VRControllerState_t &st = s_rgHand[ h ].state;
		if ( bSwap )
		{
			s_rgulHeld[ h ] = st.ulButtonPressed;
			s_rgbTriggerHeld[ h ] = st.rAxis[ 1 ].x > 0.3f;
		}
		s_rgulHeld[ h ] &= st.ulButtonPressed;
		st.ulButtonPressed &= ~s_rgulHeld[ h ];
		if ( s_rgbTriggerHeld[ h ] )
		{
			if ( st.rAxis[ 1 ].x > 0.3f )
				st.rAxis[ 1 ].x = 0;
			else
				s_rgbTriggerHeld[ h ] = false;
		}
	}
}

// the pointer's clicks on the screen: the right trigger is the left mouse button, B and Y are Escape
static void RcVrMouse( bool bDown )
{
	if ( bDown == s_bMouseDown || !s_hWnd )
		return;
	s_bMouseDown = bDown;
	RECT rc;
	GetClientRect( s_hWnd, &rc );
	int x = (int)( s_flPointerU * ( rc.right - rc.left ) ), y = (int)( ( 1 - s_flPointerV ) * ( rc.bottom - rc.top ) );
	PostMessageA( s_hWnd, bDown ? WM_LBUTTONDOWN : WM_LBUTTONUP, bDown ? MK_LBUTTON : 0, MAKELPARAM( x, y ) );
}

static void RcVrBuzz( int h, int us );

static void RcVrPointerInput( void )
{
	RcVrHand_t &L = s_rgHand[ 0 ], &R = s_rgHand[ 1 ];
	bool bTrigger = s_rgHand[ RcVrMainHand() ].state.rAxis[ 1 ].x > 0.6f;
	static bool s_bKeyDown;
	if ( s_bFinger )
		RcVrMouse( s_bFingerDown );
	else if ( s_iKey >= 0 )
	{
		// B647: the laser on the keyboard
		if ( bTrigger && !s_bKeyDown )
		{
			RcVrKeys_Press( s_iKey );
			s_flKeyLit = gEngfuncs.GetClientTime() + 0.15f;
			RcVrBuzz( RcVrMainHand(), 1500 );
		}
	}
	else if ( s_bPointerOnScreen || !bTrigger )
		RcVrMouse( bTrigger );

	s_bKeyDown = bTrigger;

	// B637: the inventory's button closes it (the trigger clicks, the stick scrolls)
	bool bInventory = false;
	for ( int c = 0; c < RCVC_RU; c++ )
	{
		if ( c != ( RcVrMainHand() ? RCVC_RT : RCVC_LT ) && RcVrBindNow( c ) == RCVB_INVENTORY && RcVrControl( c, L.state, R.state ) && !RcVrControl( c, L.old, R.old ) )
			bInventory = true;
	}
	if ( bInventory && RcIN_InventoryOpen() && !RcVrGameUIVisible() && !RcRml_VrVisible() )
		gEngfuncs.pfnClientCmd( (char *)"+inventory\n-inventory\n" );
	else if ( ( RcVrPressed( R, vr::k_EButton_ApplicationMenu ) && !RcVrWasPressed( R, vr::k_EButton_ApplicationMenu ) ) ||
		( RcVrPressed( L, vr::k_EButton_ApplicationMenu ) && !RcVrWasPressed( L, vr::k_EButton_ApplicationMenu ) ) )
	{
		// B633: one of ReCoF's pages goes a step back itself; Escape would bring the game's own menu over it
		if ( s_Object.kind != RCVP_NONE )
			RcVrPanel_Close();	// B645
		else if ( RcVrGameUIVisible() || !RcRml_VrBack() )
			RcVrKey( VK_ESCAPE );
	}

	// B633: the right stick (or the pointing hand's) scrolls lists, as the mouse wheel
	static DWORD s_dwNextWheel;
	float flWheel = R.state.rAxis[ 0 ].y;
	if ( !RcVrMainHand() && fabsf( L.state.rAxis[ 0 ].y ) > fabsf( flWheel ) )
		flWheel = L.state.rAxis[ 0 ].y;
	DWORD now = GetTickCount();
	if ( fabsf( flWheel ) > 0.5f && s_hWnd && (int)( now - s_dwNextWheel ) >= 0 )
	{
		s_dwNextWheel = now + 140;
		POINT pt = { 0, 0 };
		GetCursorPos( &pt );
		PostMessageA( s_hWnd, 0x020A /* WM_MOUSEWHEEL */, (WPARAM)( ( flWheel > 0 ? 120 : -120 ) << 16 ), MAKELPARAM( pt.x, pt.y ) );
	}
}

static void RcVrBuzz( int h, int us )
{
	if ( s_bActive && s_rgHand[ h ].valid )
		s_pSystem->TriggerHapticPulse( s_rgHand[ h ].index, 0, (unsigned short)( us > 3999 ? 3999 : us ) );
}

void RcVR_Pulse( int us )
{
	RcVrBuzz( RcVrMainHand(), us );
}

static bool RcVrSlotFull( int n )
{
	return strlen( n == 1 ? gHUD.m_szInventoryWeapon1_guess : n == 2 ? gHUD.m_szInventoryWeapon2_guess : gHUD.m_szInventoryWeapon3_guess ) > 1;
}

// the quick slot holster a hand is in: 1 right hip, 2 left hip, 3 over the right shoulder, 0 none. The
// body faces where the head faces; the hips are rc_vr_hip_drop metres under the eyes
static int RcVrHolster( const RcVrHand_t &R )
{
	if ( !R.valid || !RcVrHmdValid() )
		return 0;
	const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float f[ 3 ] = { -m.m[ 0 ][ 2 ], 0, -m.m[ 2 ][ 2 ] };
	float len = sqrtf( f[ 0 ] * f[ 0 ] + f[ 2 ] * f[ 2 ] );
	if ( len < 0.01f )
		return 0;
	f[ 0 ] /= len; f[ 2 ] /= len;
	float r[ 3 ] = { -f[ 2 ], 0, f[ 0 ] };
	float d[ 3 ] = { R.tpos[ 0 ] - m.m[ 0 ][ 3 ], R.tpos[ 1 ] - m.m[ 1 ][ 3 ], R.tpos[ 2 ] - m.m[ 2 ][ 3 ] };
	float x = d[ 0 ] * r[ 0 ] + d[ 2 ] * r[ 2 ];		// right
	float z = d[ 0 ] * f[ 0 ] + d[ 2 ] * f[ 2 ];		// forward
	float y = d[ 1 ];									// up
	float drop = rc_vr_hip_drop->value;
	struct { float x, y, z, radius; } zones[ 3 ] = {
		{ 0.22f, -drop, 0.0f, 0.2f },		// right hip
		{ -0.22f, -drop, 0.0f, 0.2f },		// left hip
		{ 0.15f, -0.1f, -0.15f, 0.2f },		// over the right shoulder
	};
	for ( int i = 0; i < 3; i++ )
	{
		float dx = x - zones[ i ].x, dy = y - zones[ i ].y, dz = z - zones[ i ].z;
		if ( dx * dx + dy * dy + dz * dz < zones[ i ].radius * zones[ i ].radius )
			return i + 1;
	}
	return 0;
}

// B638: the weapon goes to the other hand; with one in each, the two change places
static void RcVrChangeHands( void )
{
	s_iGun = !s_iGun;
	char sz[ 64 ];
	strcpy( sz, s_rgszHad[ 0 ] );
	strcpy( s_rgszHad[ 0 ], s_rgszHad[ 1 ] );
	strcpy( s_rgszHad[ 1 ], sz );
	bool bOut = s_rgbPairOut[ 0 ];
	s_rgbPairOut[ 0 ] = s_rgbPairOut[ 1 ];
	s_rgbPairOut[ 1 ] = bOut;
	s_rgbGripTaken[ 0 ] = s_rgbGripTaken[ 1 ] = true;
	RcVrBuzz( 0, 1500 );
	RcVrBuzz( 1, 1500 );
}

// B638: the free hand takes the weapon: its grip pressed at the weapon's own, and then the hands drawn apart, or the
// grip of the hand that has it pressed while both hold it. (Drawn apart along the barrel or the handle is a hold with
// both hands.) With something in each hand the first press is enough
static void RcVrPassWeapon( void )
{
	static int s_iMain = -1;
	if ( s_iMain != RcVrMainHand() )
		s_iGun = s_iMain = RcVrMainHand();

	RcVrHand_t &G = s_rgHand[ s_iGun ], &O = s_rgHand[ !s_iGun ];
	for ( int h = 0; h < 2; h++ )
		s_rgbGripTaken[ h ] = s_rgbGripTaken[ h ] && RcVrPressed( s_rgHand[ h ], vr::k_EButton_Grip );
	bool bGrip = RcVrPressed( O, vr::k_EButton_Grip );
	if ( !G.valid || !O.valid || !bGrip || !RcVrHands_Holds( s_iGun ) || !s_bOwnView )
	{
		s_bPassNear = false;
		return;
	}
	float d[ 3 ] = { O.tpos[ 0 ] - G.tpos[ 0 ], O.tpos[ 1 ] - G.tpos[ 1 ], O.tpos[ 2 ] - G.tpos[ 2 ] };
	float len = sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] );
	if ( !RcVrWasPressed( O, vr::k_EButton_Grip ) )
	{
		s_bPassNear = len < 0.16f;
		if ( s_bPassNear )
			s_rgbGripTaken[ !s_iGun ] = true;
	}
	if ( s_bTwoHand )
	{
		s_rgbGripTaken[ !s_iGun ] = true;
		s_bPassNear = s_bPassNear && len < 0.24f;		// out along the barrel: a hold with both hands, however it turns after
	}
	if ( RcVrHands_Holds( !s_iGun ) ? s_bPassNear : ( s_bPassNear && len > 0.24f && !s_bTwoHand ) ||
		( s_bTwoHand && RcVrPressed( G, vr::k_EButton_Grip ) && !RcVrWasPressed( G, vr::k_EButton_Grip ) ) )
	{
		s_bPassNear = false;
		RcVrChangeHands();
	}
}

// ------------------------------------------------------------------------------------------------------------
// B640: reloading by hand

// the gun that is loaded by hand now, NULL when the reload button does it
static const RcVrMagGun_t *RcVrMagMode( void )
{
	const RcVrMagGun_t *g = rc_vr_reload->value && s_bOwnView ? RcVrHands_MagGun( s_iGun ) : NULL;
	return g && g->id == s_iMagGun && !RcVrHands_Holds( !s_iGun ) ? g : NULL;
}

static void RcVrGunPose( RcVrHandPose_t &pose, int h = s_iGun )
{
	const RcVrHand_t &G = s_rgHand[ h ];
	memset( &pose, 0, sizeof( pose ) );
	pose.valid = G.valid;
	memcpy( pose.pos, G.pos, sizeof( pose.pos ) );
	memcpy( pose.fwd, G.fwd, sizeof( pose.fwd ) );
	memcpy( pose.right, G.right, sizeof( pose.right ) );
	memcpy( pose.up, G.up, sizeof( pose.up ) );
}

static void RcVrMagDo( const char *psz )
{
	char sz[ 48 ];
	_snprintf( sz, sizeof( sz ), "rc_vr_weapon mag %s\n", psz );
	sz[ sizeof( sz ) - 1 ] = 0;
	gEngfuncs.pfnServerCmd( sz );
}

static void RcVrGunSound( const char *psz, int h = s_iGun )
{
	if ( !psz[ 0 ] )
		return;
	char sz[ 64 ];
	_snprintf( sz, sizeof( sz ), "weapons/%s.wav", psz );
	sz[ sizeof( sz ) - 1 ] = 0;
	gEngfuncs.pfnPlaySoundByNameAtLocation( sz, 1.0, s_rgHand[ h ].pos );
}

// a magazine or an empty case falls: only a piece of scenery, twenty seconds long
static void RcVrFloorMag( const RcVrMagGun_t &g, const float *pos, const float *vel )
{
	char sz[ 64 ];
	_snprintf( sz, sizeof( sz ), g.kind == RCVG_MAG ? "models/ammo/%s.mdl" : "models/%s.mdl", g.floor );
	sz[ sizeof( sz ) - 1 ] = 0;
	struct model_s *mod = IEngineStudio.Mod_ForName( sz, 0 );
	float at[ 3 ] = { pos[ 0 ], pos[ 1 ], pos[ 2 ] };
	TEMPENTITY *t = mod ? gEngfuncs.pEfxAPI->CL_TempEntAlloc( at, mod ) : NULL;
	if ( !t )
		return;
	t->flags = FTENT_COLLIDEWORLD | FTENT_GRAVITY | FTENT_FADEOUT;
	t->die = gEngfuncs.GetClientTime() + 20;
	t->fadeSpeed = 0.5f;
	t->bounceFactor = 0.4f;
	t->entity.angles[ 0 ] = t->entity.angles[ 2 ] = 0;
	t->entity.angles[ 1 ] = s_flTurnYaw + gEngfuncs.pfnRandomFloat( -60, 60 );
	for ( int i = 0; i < 3; i++ )
		t->entity.baseline.origin[ i ] = vel[ i ];
	if ( g.kind == RCVG_MAG )
		return;
	t->flags |= FTENT_ROTATE;
	t->hitSound = g.kind == RCVG_TUBE ? BOUNCE_SHOTSHELL : BOUNCE_SHELL;
	for ( int i = 0; i < 3; i++ )
	{
		t->entity.angles[ i ] = gEngfuncs.pfnRandomFloat( -180, 180 );
		t->entity.baseline.angles[ i ] = gEngfuncs.pfnRandomFloat( -400, 400 );
	}
}

static int RcVrClip( void )
{
	return gHUD.m_Ammo.m_pWeapon ? gHUD.m_Ammo.m_pWeapon->iClip : 0;
}

// B641: n empty cases out of a place in the gun, thrown to its right and up, units a second
static void RcVrCases( const RcVrMagGun_t &g, float f, float l, float u, int n, float right, float up, int h = s_iGun )
{
	RcVrHandPose_t pose;
	RcVrGunPose( pose, h );
	float at[ 3 ] = { f, l, u }, pos[ 3 ], vel[ 3 ];
	RcVrHands_FromGun( h, pose, RcVrPalm(), at, pos );
	for ( ; n > 0; n-- )
	{
		for ( int i = 0; i < 3; i++ )
			vel[ i ] = pose.right[ i ] * right + pose.up[ i ] * up + gEngfuncs.pfnRandomFloat( -12, 12 );
		RcVrFloorMag( g, pos, vel );
	}
}

static void RcVrGunBuzz( int us )
{
	RcVrBuzz( 0, us );
	RcVrBuzz( 1, us );
}

// B641: the cylinder or the bolt opens; the empty cases leave
static void RcVrOpen( const RcVrMagGun_t &g )
{
	if ( g.kind == RCVG_CYLINDER )
	{
		RcVrCases( g, 3, 2.6f, 4, s_iCases - RcVrClip(), 0, -20 );
		s_iCases = RcVrClip();
	}
	else if ( s_iMag == 2 )
		RcVrCases( g, 12, -1, 6, 1, 60, 90 );
	RcVrMagDo( "open" );
	RcVrGunSound( g.back );
	RcVrGunBuzz( 2500 );
	s_iMag = 1;
}

static void RcVrShut( const RcVrMagGun_t &g )
{
	RcVrMagDo( "shut" );
	RcVrGunSound( g.forward );
	RcVrGunBuzz( 3000 );
	s_iMag = 0;
}

static void RcVrRack( const RcVrMagGun_t &g )
{
	RcVrMagDo( "rack" );
	RcVrGunSound( g.forward );
	RcVrBuzz( 0, 2500 );
	RcVrBuzz( 1, 2500 );
	s_iMag = 0;
}

static void RcVrMagFalls( const RcVrMagGun_t &g, int h )
{
	RcVrGunSound( g.out, h );
	RcVrBuzz( h, 2000 );
	RcVrHandPose_t pose;
	RcVrGunPose( pose, h );
	float at[ 3 ] = { g.hold[ 0 ], g.hold[ 1 ], g.magLo[ 2 ] }, pos[ 3 ];
	RcVrHands_FromGun( h, pose, RcVrPalm(), at, pos );
	RcVrFloorMag( g, pos, s_rgThrow[ h ] );
}

// the reload button with a gun that is loaded by hand: the magazine falls out, or the slide goes home
static void RcVrMagButton( const RcVrMagGun_t &g )
{
	int clip = RcVrClip();
	if ( g.kind != RCVG_MAG )
	{
		// B641: the pump or the bolt by itself; the bolt or the cylinder open and closed
		if ( s_iMag == 2 )
		{
			if ( g.kind == RCVG_TUBE )
				RcVrCases( g, 15, -1, 4, 1, 60, 60 );
			else
				RcVrCases( g, 12, -1, 6, 1, 60, 90 );
			RcVrMagDo( "rack" );
			RcVrGunSound( g.kind == RCVG_TUBE ? "shotgun/pump_seq" : "rifle/rifle_cock" );
			RcVrGunBuzz( 2500 );
			s_iMag = 0;
			s_flWork = 0.4f;
			s_bSlideBack = false;
		}
		else if ( s_iMag == 1 )
			RcVrShut( g );
		else if ( g.kind != RCVG_TUBE && ( clip < g.clip || s_iCases > clip ) )
			RcVrOpen( g );
		return;
	}
	if ( s_iMag == 2 )
		RcVrRack( g );
	else if ( !s_iMag && clip < g.clip )
	{
		RcVrMagDo( "out" );
		RcVrMagDo( "lost" );
		s_iMag = 1;
		RcVrMagFalls( g, s_iGun );
	}
}

// behind a hand's own shoulder, where the backpack is
static bool RcVrAtBackpack( int h )
{
	const RcVrHand_t &H = s_rgHand[ h ];
	if ( !H.valid || !RcVrHmdValid() )
		return false;
	const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float f[ 2 ] = { -m.m[ 0 ][ 2 ], -m.m[ 2 ][ 2 ] };
	float len = sqrtf( f[ 0 ] * f[ 0 ] + f[ 1 ] * f[ 1 ] );
	if ( len < 0.01f )
		return false;
	float dx = H.tpos[ 0 ] - m.m[ 0 ][ 3 ], dz = H.tpos[ 2 ] - m.m[ 2 ][ 3 ];
	float fwd = ( dx * f[ 0 ] + dz * f[ 1 ] ) / len, right = ( -dx * f[ 1 ] + dz * f[ 0 ] ) / len;
	float x = right - ( h ? 0.17f : -0.17f ), y = H.tpos[ 1 ] - m.m[ 1 ][ 3 ] + 0.12f, z = fwd + 0.15f;
	return x * x + y * y + z * z < 0.24f * 0.24f;
}

// how far a place in the gun is from its magazine's: half as strict downwards, as two controllers cannot be nearer
static float RcVrMagDistance( const RcVrMagGun_t &g, const float *at )
{
	float d[ 3 ] = { at[ 0 ] - g.hold[ 0 ], at[ 1 ] - g.hold[ 1 ], at[ 2 ] - g.hold[ 2 ] };
	if ( d[ 2 ] < 0 )
		d[ 2 ] *= 0.5f;
	return sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] );
}

static float RcVrBoxDistance( const float *lo, const float *hi, const float *at )
{
	float sum = 0;
	for ( int i = 0; i < 3; i++ )
	{
		float d = at[ i ] < lo[ i ] ? lo[ i ] - at[ i ] : at[ i ] > hi[ i ] ? at[ i ] - hi[ i ] : 0;
		sum += d * d;
	}
	return sqrtf( sum );
}

// B641: a gun that is loaded round by round. The free hand takes rounds from the backpack, as many as go in, and held
// at the gun they go in one after the other; the pump moves with the hand that holds it, the bolt with one that takes it
static void RcVrRounds( const RcVrMagGun_t &g, const float *at, bool bThere, float frametime )
{
	const int o = !s_iGun, clip = RcVrClip();
	const RcVrHand_t &O = s_rgHand[ o ], &G = s_rgHand[ s_iGun ];
	const bool bGrip = RcVrPressed( O, vr::k_EButton_Grip ), bNew = bGrip && !RcVrWasPressed( O, vr::k_EButton_Grip ) && !s_rgbGripTaken[ o ];
	const float now = gEngfuncs.GetClientTime();
	const bool bRoom = clip < g.clip && s_iMagReserve > 0;
	static int s_iWasGun;
	static bool s_bWasTwo;
	if ( s_iWasGun != g.id || s_iMag == 1 || s_iCases < clip )
		s_iCases = clip;
	if ( s_iWasGun != g.id )
	{
		s_iWasGun = g.id;
		s_bSlideGrab = s_bSlideBack = false;
		s_flPull = s_flWork = 0;
		s_flOpen = s_iMag == 1 ? 1.0f : 0.0f;
	}

	// the server's word on who works the pump and the bolt
	static float s_flNextAsk;
	if ( g.kind != RCVG_CYLINDER && s_bMagWorks != ( rc_vr_pump->value != 0 ) && ( now > s_flNextAsk || now < s_flNextAsk - 2 ) )
	{
		s_flNextAsk = now + 0.5f;
		RcVrMagDo( rc_vr_pump->value ? "hand 1" : "hand 0" );
	}

	// where the hand is from the bolt, which may be back, and from the closed cylinder
	float back[ 3 ] = { at[ 0 ] + ( g.kind == RCVG_BOLT ? s_flPull : 0 ), at[ 1 ], at[ 2 ] };
	const float part = RcVrBoxDistance( g.slideLo, g.slideHi, back );
	if ( !bGrip )
	{
		s_iMagHand = 0;		// what was in the hand is still in the backpack
		s_bRoundGrip = false;
	}
	else if ( bNew && bThere && bRoom )
	{
		s_iMagHand = 2;
		s_rgbGripTaken[ o ] = s_bRoundGrip = true;
		RcVrBuzz( o, 2500 );
	}
	else if ( bNew && g.kind == RCVG_BOLT && part < 8 )
	{
		s_bSlideGrab = s_rgbGripTaken[ o ] = true;
		s_flPumpFrom = at[ 0 ] + s_flPull;
		RcVrBuzz( o, 1000 );
	}
	else if ( bNew && g.kind == RCVG_CYLINDER && part < 8 )
	{
		// pulled out of the gun with a closed cylinder; an open one is pushed in
		memcpy( s_rgGrabAt, at, sizeof( s_rgGrabAt ) );
		s_bMagGrab = true;
		s_bMagFront = false;
		if ( s_iMag == 1 )
		{
			RcVrShut( g );
			s_rgbGripTaken[ o ] = true;
			s_bMagGrab = false;
		}
	}
	if ( !bGrip || s_iMagHand )
		s_bMagGrab = false;
	if ( s_bMagGrab && g.kind == RCVG_CYLINDER && s_iMag == 0 && fabsf( at[ 1 ] - s_rgGrabAt[ 1 ] ) > 5 &&
		fabsf( at[ 1 ] - s_rgGrabAt[ 1 ] ) > fabsf( at[ 0 ] - s_rgGrabAt[ 0 ] ) && fabsf( at[ 1 ] - s_rgGrabAt[ 1 ] ) > fabsf( at[ 2 ] - s_rgGrabAt[ 2 ] ) )
	{
		RcVrOpen( g );
		s_rgbGripTaken[ o ] = true;
		s_bMagGrab = s_bPassNear = s_bTwoHand = false;
	}

	// the rounds: the ones between the fingers are in front of the palm
	if ( s_iMagHand && ( g.kind == RCVG_TUBE || s_iMag == 1 ) )
	{
		RcVrHandPose_t pose;
		RcVrGunPose( pose );
		float tip[ 3 ], in[ 3 ], sum[ 2 ] = { 0, 0 };
		for ( int i = 0; i < 3; i++ )
			tip[ i ] = O.pos[ i ] + O.fwd[ i ] * 0.06f * rc_vr_scale->value;
		RcVrHands_InGun( s_iGun, pose, RcVrPalm(), tip, in );
		for ( int i = 0; i < 3; i++ )
		{
			sum[ 0 ] += ( in[ i ] - g.load[ i ] ) * ( in[ i ] - g.load[ i ] );
			sum[ 1 ] += ( at[ i ] - g.load[ i ] ) * ( at[ i ] - g.load[ i ] );
		}
		if ( sqrtf( sum[ 0 ] < sum[ 1 ] ? sum[ 0 ] : sum[ 1 ] ) < 9 && ( now > s_flNextRound || now < s_flNextRound - 2 ) )
		{
			s_flNextRound = now + 0.5f;
			if ( bRoom )
			{
				RcVrMagDo( "round" );
				RcVrGunSound( g.in );
				RcVrGunBuzz( 2500 );
				if ( g.kind == RCVG_TUBE && !clip && !s_iMag && s_bMagWorks )
					s_iMag = 2;
			}
			if ( !bRoom || clip + 1 >= g.clip || s_iMagReserve <= 1 )
				s_iMagHand = 0;
		}
	}

	if ( g.kind == RCVG_CYLINDER )
	{
		// open, a flick of the gun to the side it closes to shuts it
		static float s_flOpened;
		if ( s_iMag != 1 )
			s_flOpened = now;
		const float *t = s_rgThrow[ s_iGun ];
		float side = ( t[ 0 ] * G.right[ 0 ] + t[ 1 ] * G.right[ 1 ] + t[ 2 ] * G.right[ 2 ] ) / rc_vr_scale->value;
		if ( s_iMag == 1 && side > 1.3f && now > s_flOpened + 0.5f )
			RcVrShut( g );
		s_flOpen += ( s_iMag == 1 ? 7 : -7 ) * frametime;
		s_flPull = s_flOpen = s_flOpen < 0 ? 0 : s_flOpen > 1 ? 1 : s_flOpen;
	}
	else if ( g.kind == RCVG_BOLT )
	{
		if ( !bGrip )
			s_bSlideGrab = false;
		if ( s_bSlideGrab )
		{
			s_flPull = s_flPumpFrom - at[ 0 ];
			s_flPull = s_flPull < 0 ? 0 : s_flPull > g.travel ? g.travel : s_flPull;
			if ( s_iMag != 1 && s_flPull > g.travel * 0.85f )
				RcVrOpen( g );
			else if ( s_iMag == 1 && s_flPull < g.travel * 0.2f )
				RcVrShut( g );
		}
		else
		{
			float to = s_iMag == 1 ? g.travel : 0, step = 40 * frametime;
			s_flPull += to - s_flPull > step ? step : to - s_flPull < -step ? -step : to - s_flPull;
		}
	}
	else
	{
		// the pump: unlocked by the shot, back and forward with the hand that holds the gun by it
		if ( s_bTwoHand && !s_bWasTwo )
			s_flPumpFrom = at[ 0 ] + s_flPull;
		if ( s_iMag != 2 )
		{
			s_bSlideBack = false;
			s_flPull = 0;
			s_flPumpFrom = at[ 0 ];
		}
		else if ( s_bTwoHand )
		{
			if ( at[ 0 ] > s_flPumpFrom )
				s_flPumpFrom = at[ 0 ];
			s_flPull = s_flPumpFrom - at[ 0 ];
			if ( s_flPull > g.travel )
			{
				s_flPull = g.travel;
				s_flPumpFrom = at[ 0 ] + g.travel;
			}
			if ( !s_bSlideBack && s_flPull > g.travel * 0.7f )
			{
				s_bSlideBack = true;
				RcVrCases( g, 15, -1, 4, 1, 60, 60 );
				RcVrGunSound( g.back );
				RcVrBuzz( o, 2500 );
			}
			else if ( s_bSlideBack && s_flPull < g.travel * 0.3f )
			{
				s_bSlideBack = false;
				RcVrRack( g );
			}
		}
		else
			s_flPull = s_bSlideBack ? g.travel : 0;
	}
	s_bWasTwo = s_bTwoHand;

	float pull = s_flPull;
	if ( s_flWork > 0 )
	{
		s_flWork -= frametime;
		pull = g.travel * sinf( RCVR_PI * ( s_flWork < 0 ? 0 : s_flWork ) / 0.4f );
	}
	RcVrHands_Mag( s_iGun, s_iMagHand ? RCVM_HAND : RCVM_GONE, 0, pull, clip, s_iCases );
}

// B642: two pistols, or one with a light beside it. There is no free hand: the reload button empties them, and each one
// is loaded by taking it to a hip or behind its shoulder
static int RcVrPairReserve( const RcVrMagGun_t &g )
{
	WEAPON *w = gWR.GetWeapon( g.id );
	return w && w->iAmmoType > 0 ? gWR.CountAmmo( w->iAmmoType ) : 0;
}

static void RcVrPairDo( const char *psz, int h )
{
	char sz[ 48 ];
	_snprintf( sz, sizeof( sz ), "rc_vr_weapon pair %s %d\n", psz, h != s_iGun );
	sz[ sizeof( sz ) - 1 ] = 0;
	gEngfuncs.pfnServerCmd( sz );
}

static bool RcVrPairMode( void )
{
	return rc_vr_reload->value && s_bOwnView && RcVrPair() && ( RcVrHands_MagGun( 0 ) || RcVrHands_MagGun( 1 ) );
}

static void RcVrPairButton( void )
{
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrMagGun_t *g = RcVrHands_MagGun( h );
		int rounds = RcVrPairRounds( h );
		if ( !g || s_rgbPairOut[ h ] || rounds < 0 || rounds >= g->clip || RcVrPairReserve( *g ) <= 0 )
			continue;
		s_rgbPairOut[ h ] = true;
		RcVrPairDo( "out", h );
		if ( g->kind == RCVG_MAG )
			RcVrMagFalls( *g, h );
		else
		{
			RcVrCases( *g, 3, 2.6f, 4, g->clip - rounds, 0, -20, h );
			RcVrGunSound( g->back, h );
			RcVrBuzz( h, 2000 );
		}
	}
}

static void RcVrPairMags( void )
{
	static char s_rgszGun[ 2 ][ 64 ];
	const bool bPair = RcVrPairMode();
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrMagGun_t *g = bPair ? RcVrHands_MagGun( h ) : NULL;
		if ( !g || strcmp( s_rgszGun[ h ], RcVrHands_Name( h ) ) )
			s_rgbPairOut[ h ] = false;
		strcpy( s_rgszGun[ h ], RcVrHands_Name( h ) );
		if ( !g )
			continue;
		int zone = RcVrHolster( s_rgHand[ h ] ), rounds = RcVrPairRounds( h );
		if ( s_rgbPairOut[ h ] && ( zone == 1 || zone == 2 || RcVrAtBackpack( h ) ) && RcVrPairReserve( *g ) > 0 )
		{
			s_rgbPairOut[ h ] = false;
			RcVrPairDo( "in", h );
			RcVrGunSound( g->in, h );
			if ( rounds <= 0 || g->kind == RCVG_CYLINDER )
				RcVrGunSound( g->forward, h );
			RcVrBuzz( h, 3500 );
		}
		if ( s_rgbPairOut[ h ] )
			RcVrHands_Mag( h, RCVM_GONE, 0, g->kind == RCVG_CYLINDER ? g->travel : 0, rounds, rounds );
		else
			RcVrHands_Mag( h, g->kind == RCVG_MAG ? RCVM_IN : RCVM_ANIM, 0, 0, rounds, rounds );
	}
}

// the free hand and the gun's magazine and slide, before anything else its grip could mean
static void RcVrMagazines( float frametime )
{
	static bool s_bWasThere;
	const RcVrMagGun_t *g = RcVrMagMode();
	const int o = !s_iGun;
	const RcVrHand_t &O = s_rgHand[ o ];
	if ( !g || !O.valid || !s_rgHand[ s_iGun ].valid )
	{
		s_iMagHand = 0;
		s_bMagGrab = s_bSlideGrab = s_bWasThere = s_bRoundGrip = false;
		s_flMagDrop = s_flPull = 0;
		const RcVrMagGun_t *held = RcVrHands_MagGun( s_iGun );
		if ( held && held->id == s_iMagGun && s_iMag && !rc_vr_reload->value )
		{
			RcVrMagDo( "fix" );
			s_iMag = 0;
		}
		// B641: in a scope, or with the reload button, the pump and the bolt work by themselves again
		static float s_flNextAsk;
		float now = gEngfuncs.GetClientTime();
		if ( s_bMagWorks && ( now > s_flNextAsk || now < s_flNextAsk - 2 ) )
		{
			s_flNextAsk = now + 0.5f;
			RcVrMagDo( "hand 0" );
		}
		if ( RcVrPairMode() )
			return;		// B642: they were drawn in RcVrPairMags
		bool bOut = held && held->id == s_iMagGun && held->kind == RCVG_MAG && s_iMag == 1;
		RcVrHands_Mag( s_iGun, bOut ? RCVM_GONE : rc_vr_reload->value ? RCVM_IN : RCVM_ANIM, 0, 0, RcVrClip(), RcVrClip() );
		return;
	}

	RcVrHandPose_t pose;
	RcVrGunPose( pose );
	float at[ 3 ];
	RcVrHands_InGun( s_iGun, pose, RcVrPalm(), O.pos, at );
	const float dist = RcVrMagDistance( *g, at );
	const bool bGrip = RcVrPressed( O, vr::k_EButton_Grip ), bNew = bGrip && !RcVrWasPressed( O, vr::k_EButton_Grip );
	const bool bThere = RcVrAtBackpack( o );
	if ( bThere && !s_bWasThere && ( g->kind == RCVG_MAG ? s_iMag == 1 && ( s_iMagHand || s_iMagReserve > 0 ) : RcVrClip() < g->clip && s_iMagReserve > 0 ) )
		RcVrBuzz( o, 1000 );
	s_bWasThere = bThere;
	if ( g->kind != RCVG_MAG )
	{
		RcVrRounds( *g, at, bThere, frametime );
		return;
	}

	if ( !bGrip )
	{
		if ( s_iMagHand )
		{
			if ( s_iMagHand == 1 )
				RcVrMagDo( bThere ? "back" : "lost" );
			if ( bThere )
				RcVrBuzz( o, 2000 );
			else
				RcVrFloorMag( *g, O.pos, s_rgThrow[ o ] );
			s_iMagHand = 0;
		}
		if ( s_bSlideGrab && s_iMag == 2 && ( g->bLocks || s_flPull > g->travel * 0.5f ) )
			RcVrRack( *g );
		s_bSlideGrab = s_bMagGrab = false;
		s_flPull = 0;
	}
	else if ( bNew && !s_rgbGripTaken[ o ] )
	{
		memcpy( s_rgGrabAt, at, sizeof( at ) );
		if ( s_iMag == 2 && RcVrBoxDistance( g->slideLo, g->slideHi, at ) < 8 )
		{
			s_bSlideGrab = s_rgbGripTaken[ o ] = true;
			s_bSlideBack = false;
			RcVrBuzz( o, 1000 );
		}
		else if ( s_iMag == 1 && bThere && s_iMagReserve > 0 )
		{
			s_iMagHand = 2;
			s_bMagAway = s_rgbGripTaken[ o ] = true;
			RcVrBuzz( o, 2500 );
		}
		else if ( s_iMag != 1 && dist < 8 )
		{
			// a pistol's is inside its grip, where a hand that steadies it goes as well: only down takes it out
			s_bMagGrab = true;
			s_bMagFront = fabsf( g->hold[ 0 ] ) > 5;
			if ( s_bMagFront )
				s_rgbGripTaken[ o ] = true;
		}
	}

	if ( s_bMagGrab )
	{
		float down = s_rgGrabAt[ 2 ] - at[ 2 ], dx = at[ 0 ] - s_rgGrabAt[ 0 ], dy = at[ 1 ] - s_rgGrabAt[ 1 ];
		s_flMagDrop = down < 2 ? 0 : down > 6 ? 4 : down - 2;
		if ( down > 6 && sqrtf( dx * dx + dy * dy ) < down * 1.5f )
		{
			RcVrMagDo( "out" );
			RcVrGunSound( g->out );
			RcVrBuzz( o, 2500 );
			RcVrBuzz( s_iGun, 1000 );
			s_iMag = 1;
			s_iMagHand = 1;
			s_rgbGripTaken[ o ] = true;
			s_bMagGrab = s_bMagAway = s_bPassNear = s_bTwoHand = false;
		}
	}
	else if ( s_flMagDrop > 0 )
	{
		s_flMagDrop -= 40 * frametime;
		if ( s_flMagDrop < 0 )
			s_flMagDrop = 0;
	}

	if ( s_iMagHand && s_iMag == 1 )
	{
		if ( dist > 7.5f )
			s_bMagAway = true;	// the one just taken out does not jump back in
		else if ( dist < 6 && s_bMagAway )
		{
			int clip = gHUD.m_Ammo.m_pWeapon ? gHUD.m_Ammo.m_pWeapon->iClip : 0;
			RcVrMagDo( s_iMagHand == 1 ? "own" : "in" );
			RcVrGunSound( g->in );
			RcVrBuzz( 0, 3000 );
			RcVrBuzz( 1, 3000 );
			s_iMag = clip > 0 ? 0 : 2;	// hl.dll says it better in a moment
			s_iMagHand = 0;
			s_flMagDrop = 5;
		}
	}

	float pull = 0;
	if ( s_bSlideGrab )
	{
		s_flPull = s_rgGrabAt[ 0 ] - at[ 0 ];
		s_flPull = s_flPull < 0 ? 0 : s_flPull > g->travel ? g->travel : s_flPull;
		if ( !s_bSlideBack && s_flPull > g->travel * 0.8f )
		{
			s_bSlideBack = true;
			RcVrGunSound( g->back );
			RcVrBuzz( o, 2500 );
		}
		pull = g->bLocks ? 0 : s_flPull;	// an empty one is back already
	}
	RcVrHands_Mag( s_iGun, s_iMagHand ? RCVM_HAND : s_iMag == 1 ? RCVM_GONE : RCVM_IN, s_flMagDrop, pull, 0, 0 );
}

// B639: what a hand holds leaves it, with the hand's speed (hl.dll rc_vrweapon.cpp)
static void RcVrLetGo( int h )
{
	const RcVrHand_t &H = s_rgHand[ h ];
	if ( !H.valid || !RcVrHands_Holds( h ) )
		return;
	char sz[ 256 ];
	s_rgszHad[ h ][ 0 ] = 0;
	if ( s_rgZone[ h ] )
	{
		// B642: in a holster it stays there
		_snprintf( sz, sizeof( sz ), "rc_vr_weapon put %d %d\n", h == s_iGun ? 0 : 1, s_rgZone[ h ] );
		gEngfuncs.pfnServerCmd( sz );
		RcVrBuzz( h, 2500 );
		return;
	}
	const float *t = s_rgThrow[ h ];
	_snprintf( sz, sizeof( sz ), "rc_vr_weapon drop %d %.1f %.1f %.1f %.0f %.0f %.0f %.2f %.2f %.2f %.2f %.2f %.2f\n", h == s_iGun ? 0 : 1,
		H.pos[ 0 ] - s_rgGameEye[ 0 ], H.pos[ 1 ] - s_rgGameEye[ 1 ], H.pos[ 2 ] - s_rgGameEye[ 2 ], t[ 0 ], t[ 1 ], t[ 2 ],
		H.fwd[ 0 ], H.fwd[ 1 ], H.fwd[ 2 ], H.up[ 0 ], H.up[ 1 ], H.up[ 2 ] );
	sz[ sizeof( sz ) - 1 ] = 0;
	gEngfuncs.pfnServerCmd( sz );
	RcVrBuzz( h, 1000 );
}

// B639: the things in the world within reach of each hand (20 cm from the model's box): weapons, clips, keys; 0 for none.
// renderfx 99 is what the game gives them all
static void RcVrInReach( int *rgItem )
{
	rgItem[ 0 ] = rgItem[ 1 ] = 0;
	float rgBest[ 2 ] = { 0.2f * rc_vr_scale->value, 0.2f * rc_vr_scale->value };
	cl_entity_t *pLocal = gEngfuncs.GetLocalPlayer();
	if ( !pLocal )
		return;
	for ( int i = gEngfuncs.GetMaxClients() + 1; i < 2048; i++ )
	{
		cl_entity_t *ent = gEngfuncs.GetEntityByIndex( i );
		if ( !ent )
			break;
		if ( ent->curstate.renderfx != 99 || ent->curstate.messagenum != pLocal->curstate.messagenum || !ent->model ||
			ent->model->type != mod_studio || ( ent->curstate.effects & EF_NODRAW ) )
			continue;
		float d[ 3 ] = { ent->origin[ 0 ] - s_rgGameEye[ 0 ], ent->origin[ 1 ] - s_rgGameEye[ 1 ], ent->origin[ 2 ] - s_rgGameEye[ 2 ] };
		if ( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] > 160 * 160 )
			continue;
		studiohdr_t *hdr = (studiohdr_t *)IEngineStudio.Mod_Extradata( ent->model );
		if ( !hdr || hdr->numseq < 1 )
			continue;
		const mstudioseqdesc_t *seq = (const mstudioseqdesc_t *)( (byte *)hdr + hdr->seqindex );
		float a = ent->angles[ 1 ] * RCVR_PI / 180, ca = cosf( a ), sa = sinf( a );
		for ( int h = 0; h < 2; h++ )
		{
			if ( !s_rgHand[ h ].valid )
				continue;
			const float *p = s_rgHand[ h ].pos;
			float x = p[ 0 ] - ent->origin[ 0 ], y = p[ 1 ] - ent->origin[ 1 ];
			float local[ 3 ] = { x * ca + y * sa, -x * sa + y * ca, p[ 2 ] - ent->origin[ 2 ] };
			float sum = 0;
			for ( int k = 0; k < 3; k++ )
			{
				// a hand on the real floor may be a little under the game's
				float lo = seq->bbmin[ k ] - ( k == 2 ? 6 : 0 ), hi = seq->bbmax[ k ];
				float out = local[ k ] < lo ? lo - local[ k ] : local[ k ] > hi ? local[ k ] - hi : 0;
				sum += out * out;
			}
			if ( sqrtf( sum ) < rgBest[ h ] )
			{
				rgBest[ h ] = sqrtf( sum );
				rgItem[ h ] = i;
			}
		}
	}
}

// B639: the hands take things from the world by their grips, a buzz when one is within reach
static void RcVrGrabItems( void )
{
	static int s_rgLast[ 2 ];
	int rgItem[ 2 ];
	RcVrInReach( rgItem );
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrHand_t &H = s_rgHand[ h ];
		if ( rgItem[ h ] && rgItem[ h ] != s_rgLast[ h ] )
			RcVrBuzz( h, 1200 );
		s_rgLast[ h ] = rgItem[ h ];
		if ( !rgItem[ h ] || s_rgbGripTaken[ h ] || s_bTwoHand || !RcVrPressed( H, vr::k_EButton_Grip ) || RcVrWasPressed( H, vr::k_EButton_Grip ) )
			continue;
		s_rgbGripTaken[ h ] = true;
		char sz[ 96 ];
		_snprintf( sz, sizeof( sz ), "rc_vr_weapon grab %d %.1f %.1f %.1f %d\n", rgItem[ h ], H.pos[ 0 ] - s_rgGameEye[ 0 ],
			H.pos[ 1 ] - s_rgGameEye[ 1 ], H.pos[ 2 ] - s_rgGameEye[ 2 ], h == s_iGun ? 0 : 1 );
		sz[ sizeof( sz ) - 1 ] = 0;
		gEngfuncs.pfnServerCmd( sz );
		RcVrBuzz( h, 2500 );
		cl_entity_t *ent = gEngfuncs.GetEntityByIndex( rgItem[ h ] );
		if ( strstr( ent->model->name, "/w_" ) )
		{
			s_iTake = h;	// a weapon goes into the hand that took it
			s_flTake = gEngfuncs.GetClientTime() + 2;
		}
	}
}

// B639, rc_vr_holdgrip: a closed grip holds what the hand has, and opening it lets it fall, or gives it to the other hand
// if that one has it too. Until its first grip a weapon stays in the hand, and in a holster it goes there
static void RcVrGripHold( void )
{
	for ( int h = 0; h < 2; h++ )
	{
		if ( !rc_vr_holdgrip->value || !s_bOwnView || !RcVrHands_Holds( h ) || !s_rgHand[ h ].valid )
		{
			s_rgbGripped[ h ] = false;
			continue;
		}
		if ( RcVrPressed( s_rgHand[ h ], vr::k_EButton_Grip ) )
		{
			s_rgbGripped[ h ] = true;
			continue;
		}
		if ( !s_rgbGripped[ h ] )
			continue;
		s_rgbGripped[ h ] = false;
		if ( h == s_iGun && !RcVrHands_Holds( !h ) && RcVrPressed( s_rgHand[ !h ], vr::k_EButton_Grip ) &&
			( s_bTwoHand || s_rgbGripTaken[ !h ] ) && !s_iMagHand && !s_bSlideGrab )
		{
			RcVrChangeHands();
			return;
		}
		RcVrLetGo( h );
	}
}

// B643: how each kind of gun is loaded by hand, once each: rc_vr_hints has a bit for every hint that was shown
static void RcVrHints( float frametime )
{
	static const char *rgHints[] = { "vr_magazine", "vr_shotgun", "vr_revolver", "vr_rifle", "vr_pair", "vr_drop" };	// 0 to 3: RCVG_
	static float s_flHeld;
	static int s_iWhat = -1;
	int what = -1, shown = (int)rc_vr_hints->value;
	if ( s_bOwnView && RcVrHands_Holds( s_iGun ) && rc_vr_handshots->value && !gHUD.m_iHideHUDDisplay )
	{
		const RcVrMagGun_t *g = RcVrMagMode();
		what = RcVrPairMode() ? 4 : g ? g->kind : 5;
		if ( shown & 1 << what )
			what = 5;
	}
	s_flHeld = what == s_iWhat ? s_flHeld + frametime : 0;
	s_iWhat = what;
	cvar_t *pOff = gEngfuncs.pfnGetCvarPointer( "sv_disablehints" );
	if ( what < 0 || ( shown & 1 << what ) || s_flHeld < ( what == 5 ? 20 : 3 ) || ( pOff && pOff->value ) || RcHintBusy() )
		return;
	RcShowHint( (char *)rgHints[ what ], (char *)RCVR_HINTS );
	gEngfuncs.Cvar_SetValue( "rc_vr_hints", (float)( shown | 1 << what ) );
}

void RcVR_CreateMove( float frametime, struct usercmd_s *cmd, int active, int bAim )
{
	if ( !s_bActive )
		return;

	RcVrPollEvents();
	if ( !s_bActive )
		return;
	RcVrReadControllers();

	// the hands and the head for this frame's aim (the view updates them again)
	float ang[ 3 ];
	gEngfuncs.GetViewAngles( ang );

	// a turn not made here (the server's: a spawn, a teleport, a scene; or the desktop mouse) turns the world
	if ( !bAim )
	{
		ang[ 0 ] = cmd->viewangles[ 0 ];
		ang[ 1 ] = cmd->viewangles[ 1 ];
	}
	else if ( s_bAnglesSet )
	{
		float d = ang[ 1 ] - s_rgLastSetAngles[ 1 ];
		while ( d > 180 ) d -= 360;
		while ( d < -180 ) d += 360;
		if ( fabsf( d ) > 0.5f )
			RcVrTurn( d );
	}

	RcVrHand_t &L = s_rgHand[ 0 ], &R = s_rgHand[ 1 ];
	s_bCursorMode = RcIN_MouseFree() != 0 || !active;
	RcVrHoldMask( s_bCursorMode );

	// B632: A held half a second in a camera scene skips it (rc_cutscene_skip, as Enter); held, so that a press meant as
	// a reload does not
	static float s_flSkipHeld;
	static bool s_bSkipLatch;	// back in the game A counts again only once it was let go (no reload after the skip)
	if ( !s_bOwnView && !s_bCursorMode && active && RcVrPressed( R, vr::k_EButton_A ) )
	{
		s_bSkipLatch = true;
		if ( s_flSkipHeld >= 0 && ( s_flSkipHeld += frametime ) > 0.5f )
		{
			s_flSkipHeld = -1;
			gEngfuncs.pfnServerCmd( (char *)"rc_cutscene_skip" );
			if ( R.valid )
				s_pSystem->TriggerHapticPulse( R.index, 0, 3000 );
		}
	}
	else if ( !RcVrPressed( R, vr::k_EButton_A ) )
	{
		s_flSkipHeld = 0;
		s_bSkipLatch = false;
	}

	// both grips held 1.5 s: recentre
	if ( RcVrPressed( L, vr::k_EButton_Grip ) && RcVrPressed( R, vr::k_EButton_Grip ) && !s_bTwoHand && !s_rgbGripped[ 0 ] && !s_rgbGripped[ 1 ] )
	{
		s_flBothGrips += frametime;
		if ( s_flBothGrips > 1.5f )
		{
			s_flBothGrips = -100;
			s_bRecentre = true;
		}
	}
	else
		s_flBothGrips = 0;

	if ( s_bCursorMode )
	{
		// a menu, the console or a panel (the inventory) has the mouse: the right hand points and clicks
		RcVrReleaseButtons();
		RcVrPointerInput();
		s_bAnglesSet = false;
		return;
	}

	// B630: the click that closed the menu or loaded the save lets the mouse button go here: only the pointer posted the
	// release, so a trigger still down as the game took over left MOUSE1 held, and the weapon fired without end
	RcVrMouse( false );

	// a hit buzzes both hands, longer for more damage
	static int s_iLastHealth = -1;
	int iHealth = gHUD.m_Health.m_iHealth;
	if ( s_iLastHealth > 0 && iHealth < s_iLastHealth && iHealth >= 0 )
	{
		int us = ( s_iLastHealth - iHealth ) * 200;
		if ( us > 3999 ) us = 3999;
		if ( us < 1000 ) us = 1000;
		for ( int h = 0; h < 2; h++ )
		{
			if ( s_rgHand[ h ].valid )
				s_pSystem->TriggerHapticPulse( s_rgHand[ h ].index, 0, (unsigned short)us );
		}
	}
	s_iLastHealth = iHealth;

	// the hands with this frame's buttons first (the two-handed hold decides what the left grip does)
	if ( s_bOwnView )
		RcVrUpdateBody( s_rgGameEye, s_flTurnYaw, true );
	RcVrPairMags();
	RcVrMagazines( frametime );
	RcVrPassWeapon();

	// melee weapons: a swing of the weapon's hand faster than rc_vr_swing metres a second attacks (the server's trace
	// goes where the hand points); the trigger still works
	static float s_rgflSwingUntil[ 2 ], s_rgflSwingNext[ 2 ];
	float now = gEngfuncs.GetClientTime();
	bool rgSwing[ 2 ] = { false, false };
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrHand_t &H = s_rgHand[ h ];
		const bool bPair = RcVrPair();
		if ( rc_vr_swing->value <= 0 || !H.valid || H.index >= vr::k_unMaxTrackedDeviceCount || !gHUD.m_Ammo.m_pWeapon || ( h != s_iGun && !bPair ) )
			continue;
		static const char *rgMelee[] = { "switchblade", "nightstick", "sledgehammer", "axe", "branch", "pickaxe", "shovel", "hammer", "knife", NULL };
		const char *pszWeapon = bPair ? RcVrHands_Name( h ) : gHUD.m_Ammo.m_pWeapon->szName;
		bool bMelee = false;
		for ( int i = 0; rgMelee[ i ] && !bMelee; i++ )
			bMelee = strstr( pszWeapon, rgMelee[ i ] ) != NULL;
		const vr::HmdVector3_t &v = s_rgPoses[ H.index ].vVelocity;
		float speed = sqrtf( v.v[ 0 ] * v.v[ 0 ] + v.v[ 1 ] * v.v[ 1 ] + v.v[ 2 ] * v.v[ 2 ] );
		if ( bMelee && speed > rc_vr_swing->value && ( now >= s_rgflSwingNext[ h ] || now < s_rgflSwingNext[ h ] - 5 ) )
		{
			s_rgflSwingUntil[ h ] = now + 0.12f;
			s_rgflSwingNext[ h ] = now + 0.45f;
			s_pSystem->TriggerHapticPulse( H.index, 0, 3000 );
		}
		rgSwing[ h ] = now < s_rgflSwingUntil[ h ];
	}

	// B639: how fast each hand moves, for a throw, and how long its grip has been down
	for ( int h = 0; h < 2; h++ )
	{
		s_rgflGripTime[ h ] = RcVrPressed( s_rgHand[ h ], vr::k_EButton_Grip ) ? s_rgflGripTime[ h ] + frametime : 0;
		float now[ 3 ] = { 0, 0, 0 }, *kept = s_rgThrow[ h ];
		if ( s_rgHand[ h ].valid && s_rgHand[ h ].index < vr::k_unMaxTrackedDeviceCount )
			RcVrDirToGame( s_rgPoses[ s_rgHand[ h ].index ].vVelocity.v, now, s_flTurnYaw );
		float fade = 1 - 8 * frametime;
		if ( fade < 0 )
			fade = 0;
		for ( int i = 0; i < 3; i++ )
		{
			now[ i ] *= rc_vr_scale->value;
			kept[ i ] *= fade;
		}
		if ( now[ 0 ] * now[ 0 ] + now[ 1 ] * now[ 1 ] + now[ 2 ] * now[ 2 ] > kept[ 0 ] * kept[ 0 ] + kept[ 1 ] * kept[ 1 ] + kept[ 2 ] * kept[ 2 ] )
			memcpy( kept, now, sizeof( now ) );
	}
	if ( s_bOwnView )
		RcVrGrabItems();

	// a grip in a holster takes its quick slot into that hand (a buzz when the hand comes into one), or puts its own weapon
	// away; elsewhere it is a button. A weapon that is let go in one goes there too (RcVrLetGo), also in an empty one
	for ( int h = 0; h < 2; h++ )
	{
		const RcVrHand_t &hand = s_rgHand[ h ];
		int zone = rc_vr_holsters->value ? RcVrHolster( hand ) : 0;
		s_rgZone[ h ] = s_bOwnView && RcVrHands_Holds( h ) && rc_vr_handshots->value ? zone : 0;
		if ( zone && !RcVrSlotFull( zone ) && !( s_rgZone[ h ] && ( s_rgbGripped[ h ] || ( h == RcVrDropHand() && s_flNextHeld >= 0.3f ) ) ) )
			zone = 0;	// nothing in it
		if ( zone && zone != s_rgLastZone[ h ] )
			RcVrBuzz( h, 800 );
		s_rgLastZone[ h ] = zone;
		if ( !zone || !RcVrSlotFull( zone ) || s_rgbGripTaken[ h ] || s_bTwoHand || !RcVrPressed( hand, vr::k_EButton_Grip ) || RcVrWasPressed( hand, vr::k_EButton_Grip ) )
			continue;
		char sz[ 32 ];
		if ( rc_vr_handshots->value )
			_snprintf( sz, sizeof( sz ), "rc_vr_weapon take %d %d\n", zone, h == s_iGun ? 0 : 1 );
		else
			_snprintf( sz, sizeof( sz ), "quicksel %d\n", zone );
		sz[ sizeof( sz ) - 1 ] = 0;
		gEngfuncs.pfnServerCmd( sz );
		s_iQuickSlot = zone;
		s_iTake = h;
		s_flTake = gEngfuncs.GetClientTime() + 2;
		RcVrBuzz( h, 2000 );
		s_rgbGripTaken[ h ] = true;
	}

	RcVrGripHold();
	RcVrHints( frametime );

	// crouching for real crouches the player: the head 20 units (about half a metre) under where it was at the last
	// recentre, standing again over 12
	if ( rc_vr_physcrouch->value && RcVrHmdValid() && s_bOwnView )
	{
		float drop = ( s_rgRef[ 1 ] - s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking.m[ 1 ][ 3 ] ) * rc_vr_scale->value;
		if ( !s_bPhysCrouch && drop > 20 )
			s_bPhysCrouch = true;
		else if ( s_bPhysCrouch && drop < 12 )
			s_bPhysCrouch = false;
	}
	else
		s_bPhysCrouch = false;

	// B637: the buttons, as the player has them (rc_vr_bind_*). Without a button for the menu, Y opens it
	bool rgHeld[ RCVB_COUNT ] = { false }, rgPress[ RCVB_COUNT ] = { false };
	bool bMenuBound = false;
	for ( int c = 0; c < RCVC_COUNT; c++ )
		bMenuBound |= RcVrBindNow( c ) == RCVB_MENU;
	for ( int c = 0; c < RCVC_COUNT; c++ )
	{
		bool bDown = RcVrControl( c, L.state, R.state );
		if ( c == RCVC_LG )
			bDown = bDown && ( !RcVrPressed( R, vr::k_EButton_Grip ) || s_rgbGripped[ 1 ] ) && !s_bTwoHand && !s_rgbGripTaken[ 0 ];	// with both grips: recentre
		else if ( c == RCVC_RG )
			bDown = bDown && !s_bTwoHand && !s_rgbGripTaken[ 1 ];
		else if ( c == RCVC_A )
			bDown = bDown && !s_bSkipLatch;
		// a grip that holds a weapon is its button only as it closes
		if ( ( c == RCVC_LG && s_rgbGripped[ 0 ] && s_rgflGripTime[ 0 ] > 0.1f ) || ( c == RCVC_RG && s_rgbGripped[ 1 ] && s_rgflGripTime[ 1 ] > 0.1f ) )
			bDown = false;
		int act = c == RCVC_Y && !bMenuBound ? RCVB_MENU : RcVrBindNow( c );
		if ( bDown )
		{
			rgHeld[ act ] = true;
			if ( !s_rgCtlDown[ c ] )
				rgPress[ act ] = true;
			if ( act == RCVB_NEXTSLOT )
				s_iNextHand = c >= RCVC_RT;
		}
		s_rgCtlDown[ c ] = bDown;
	}
	if ( const RcVrMagGun_t *gun = RcVrMagMode() )
	{
		// B640: the reload button is the magazine's release, and the slide's
		if ( rgPress[ RCVB_RELOAD ] )
			RcVrMagButton( *gun );
		rgHeld[ RCVB_RELOAD ] = false;
	}
	else if ( RcVrPairMode() )
	{
		if ( rgPress[ RCVB_RELOAD ] )
			RcVrPairButton();
		rgHeld[ RCVB_RELOAD ] = false;
	}
	// B639: the next weapon's button held 0.3 s (a buzz) and let go drops or throws the weapon; a shorter press is the next
	// weapon, as it is let go
	rgPress[ RCVB_NEXTSLOT ] = false;
	if ( rgHeld[ RCVB_NEXTSLOT ] )
	{
		if ( s_flNextHeld < 0.3f && s_flNextHeld + frametime >= 0.3f && RcVrHands_Holds( RcVrDropHand() ) && s_bOwnView )
			RcVrBuzz( RcVrDropHand(), 3000 );
		s_flNextHeld += frametime;
	}
	else if ( s_flNextHeld > 0 )
	{
		if ( s_flNextHeld >= 0.3f && RcVrHands_Holds( RcVrDropHand() ) && s_bOwnView )
			RcVrLetGo( RcVrDropHand() );
		else
			rgPress[ RCVB_NEXTSLOT ] = true;
		s_flNextHeld = 0;
	}
	const bool bPair = RcVrPair();
	rgHeld[ RCVB_ATTACK ] |= rgSwing[ s_iGun ];
	if ( bPair )
		rgHeld[ RCVB_ATTACK2 ] |= rgSwing[ !s_iGun ];
	static bool s_rgPulled[ 2 ];
	for ( int i = 0; i < 2; i++ )
	{
		// B642: of two weapons, each trigger is the one's in its hand, which aims from then on
		int h = i ? !s_iGun : s_iGun, act = i ? RCVB_ATTACK2 : RCVB_ATTACK;
		if ( rgHeld[ act ] && !s_rgPulled[ i ] && ( !i || bPair ) )
		{
			s_iAim = h;
			RcVrBuzz( h, 2000 );
		}
		s_rgPulled[ i ] = rgHeld[ act ];
	}
	if ( !bPair )
		s_iAim = s_iGun;
	else
	{
		// the game's right weapon, the view model in the main hand, has the second attack
		bool b = rgHeld[ RCVB_ATTACK ];
		rgHeld[ RCVB_ATTACK ] = rgHeld[ RCVB_ATTACK2 ];
		rgHeld[ RCVB_ATTACK2 ] = b;
	}
	rgHeld[ RCVB_DUCK ] |= s_bPhysCrouch;
	for ( int act = 0; act < RCVB_COUNT; act++ )
	{
		if ( s_rgActions[ act ].cmd[ 0 ] == '+' )
		{
			RcVrButton( act, rgHeld[ act ] );
			continue;
		}
		if ( !rgPress[ act ] )
			continue;
		if ( act == RCVB_MENU )
		{
			if ( RcVrMenu_On() )
				RcRml_VrMenuGame();	// B633
			else
				RcVrKey( VK_ESCAPE );
			continue;
		}
		int slot = act;
		if ( act == RCVB_NEXTSLOT )
		{
			// B639: the next one with something in it: a dropped weapon leaves its slot empty
			int n = s_iQuickSlot % 3;
			for ( int i = 0; i < 2 && !RcVrSlotFull( n + 1 ); i++ )
				n = ( n + 1 ) % 3;
			slot = RCVB_SLOT1 + n;
		}
		if ( slot >= RCVB_SLOT1 && slot <= RCVB_SLOT3 )
			s_iQuickSlot = slot - RCVB_SLOT1 + 1;
		char cmd[ 32 ];
		_snprintf( cmd, sizeof( cmd ), "%s\n", s_rgActions[ slot ].cmd );
		cmd[ sizeof( cmd ) - 1 ] = 0;
		if ( cmd[ 0 ] != '\n' )
			gEngfuncs.pfnClientCmd( cmd );
	}

	// turning: snap (rc_vr_snapturn degrees) or smooth (rc_vr_snapturn 0, rc_vr_turnspeed degrees a second)
	float tx = R.state.rAxis[ 0 ].x;
	if ( rc_vr_snapturn->value > 0 )
	{
		if ( fabsf( tx ) > 0.7f && !s_bTurnLatch )
		{
			s_bTurnLatch = true;
			RcVrTurn( tx > 0 ? -rc_vr_snapturn->value : rc_vr_snapturn->value );
		}
		else if ( fabsf( tx ) < 0.3f )
			s_bTurnLatch = false;
	}
	else if ( fabsf( tx ) > 0.15f )
		RcVrTurn( -tx * rc_vr_turnspeed->value * frametime );

	const RcVrHand_t &G = s_rgHand[ s_iAim ];

	// the hands and the head for the aim, from the last view's game eye
	if ( s_bOwnView )
		RcVrUpdateBody( s_rgGameEye, s_flTurnYaw, true );

	// aim: the server shoots from the eye, so it is aimed at the point the right hand points at
	float aim[ 3 ] = { ang[ 0 ], ang[ 1 ], 0 };
	s_bAimPoint = false;
	bool bHeadAim = gHUD.m_iLadder_guess || s_iWaterLevel >= 2;
	if ( !bAim )
	{
		// the wheelchair or a dead player: the game's own angles
	}
	else if ( bHeadAim && RcVrHmdValid() )
	{
		// on a ladder or under water the view's pitch is the way up or down: the head gives it
		const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
		float tf[ 3 ] = { -m.m[ 0 ][ 2 ], -m.m[ 1 ][ 2 ], -m.m[ 2 ][ 2 ] }, f[ 3 ];
		RcVrDirToGame( tf, f, s_flTurnYaw );
		float sp = -f[ 2 ];
		if ( sp > 1 ) sp = 1;
		if ( sp < -1 ) sp = -1;
		aim[ 0 ] = asinf( sp ) * 180 / RCVR_PI;
		aim[ 1 ] = atan2f( f[ 1 ], f[ 0 ] ) * 180 / RCVR_PI;
	}
	else if ( G.valid && s_bOwnView )
	{
		float end[ 3 ], gun[ 3 ];
		RcVrGunOrigin( gun );
		for ( int i = 0; i < 3; i++ )
			end[ i ] = gun[ i ] + G.fwd[ i ] * 8192;
		pmtrace_t *tr = gEngfuncs.PM_TraceLine( gun, end, PM_TRACELINE_PHYSENTSONLY, 2, -1 );
		float hit[ 3 ];
		VectorCopy( tr->endpos, hit );
		VectorCopy( hit, s_rgAimPoint );
		s_bAimPoint = tr->fraction < 1;
		float d[ 3 ] = { hit[ 0 ] - s_rgGameEye[ 0 ], hit[ 1 ] - s_rgGameEye[ 1 ], hit[ 2 ] - s_rgGameEye[ 2 ] };
		float len = sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] );
		if ( len < 32 || rc_vr_handshots->value )
		{
			// the shots leave from the hand (B530), or the point is too close to aim at from the eye: the hand's
			// own direction
			d[ 0 ] = G.fwd[ 0 ]; d[ 1 ] = G.fwd[ 1 ]; d[ 2 ] = G.fwd[ 2 ];
		}
		float xy = sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] );
		aim[ 0 ] = -atan2f( d[ 2 ], xy ) * 180 / RCVR_PI;
		aim[ 1 ] = atan2f( d[ 1 ], d[ 0 ] ) * 180 / RCVR_PI;
	}
	else if ( RcVrHmdValid() && s_bOwnView )
	{
		// no weapon hand: aim with the head
		aim[ 1 ] = s_flTurnYaw + RcVrHmdYaw();
	}

	// movement: the left stick, relative to the head (or the left hand), turned into the aim's frame
	float mx = L.state.rAxis[ 0 ].x, my = L.state.rAxis[ 0 ].y;
	float mag = sqrtf( mx * mx + my * my );
	float turn = rc_vr_snapturn->value > 0 ? 0 : fabsf( tx );
	float motion = ( mag > 0.15f ? mag : 0 ) > turn ? ( mag > 0.15f ? mag : 0 ) : turn;
	if ( motion > 1 ) motion = 1;
	s_flMotion += ( motion - s_flMotion ) * ( frametime * 8 < 1 ? frametime * 8 : 1 );
	float flStick = 0;	// the stick's speed
	float af[ 3 ] = { 1, 0, 0 }, ar[ 3 ] = { 0, -1, 0 };
	RcVrRotZ( af, aim[ 1 ] );
	RcVrRotZ( ar, aim[ 1 ] );
	if ( mag > 0.15f )
	{
		if ( mag > 1 )
		{
			mx /= mag; my /= mag; mag = 1;
		}
		float yaw = s_flTurnYaw + ( RcVrHmdValid() ? RcVrHmdYaw() : 0 );
		if ( rc_vr_movehand->value && L.valid )
			yaw = atan2f( L.fwd[ 1 ], L.fwd[ 0 ] ) * 180 / RCVR_PI;
		float wf[ 3 ] = { 1, 0, 0 }, wr[ 3 ] = { 0, -1, 0 };
		RcVrRotZ( wf, yaw );
		RcVrRotZ( wr, yaw );
		float w[ 2 ] = { wf[ 0 ] * my + wr[ 0 ] * mx, wf[ 1 ] * my + wr[ 1 ] * mx };
		float speed = 400;
		cvar_t *pFwd = gEngfuncs.pfnGetCvarPointer( "cl_forwardspeed" );
		if ( pFwd && pFwd->value > 0 )
			speed = pFwd->value;
		cmd->forwardmove += ( w[ 0 ] * af[ 0 ] + w[ 1 ] * af[ 1 ] ) * speed;
		cmd->sidemove += ( w[ 0 ] * ar[ 0 ] + w[ 1 ] * ar[ 1 ] ) * speed;
		flStick = mag * speed;
	}

	// B635: the body walks to where the head is: from 8 units off (about 20 cm, a lean stays a lean) until it is under
	// it. Not on a ladder or in water, where walking climbs or swims
	if ( rc_vr_roomscale->value && bAim && s_bOwnView && !bHeadAim && RcVrHmdValid() && !gEngfuncs.IsSpectateOnly() )
	{
		const vr::HmdMatrix34_t &m = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
		float off[ 3 ] = { m.m[ 0 ][ 3 ] - s_rgRef[ 0 ], 0, m.m[ 2 ][ 3 ] - s_rgRef[ 2 ] }, g[ 3 ];
		RcVrDirToGame( off, g, s_flTurnYaw );
		g[ 0 ] *= rc_vr_scale->value;
		g[ 1 ] *= rc_vr_scale->value;
		float len = sqrtf( g[ 0 ] * g[ 0 ] + g[ 1 ] * g[ 1 ] );
		s_bFollow = len > ( s_bFollow ? 3.0f : 8.0f );
		if ( s_bFollow )
		{
			float speed = len * 10;
			if ( speed < 60 ) speed = 60;	// slow at the end: the player slides on a little
			if ( speed > 250 ) speed = 250;
			g[ 0 ] *= speed / len;
			g[ 1 ] *= speed / len;
			cmd->forwardmove += g[ 0 ] * af[ 0 ] + g[ 1 ] * af[ 1 ];
			cmd->sidemove += g[ 0 ] * ar[ 0 ] + g[ 1 ] * ar[ 1 ];
			s_flFollowShare = speed / ( speed + flStick );
			s_flFollowUntil = gEngfuncs.GetClientTime() + 0.2f;
		}
		else if ( flStick > 0 )
			s_flFollowUntil = 0;	// only the stick moves the body now
	}
	else
		s_bFollow = false;

	if ( !bAim )
	{
		s_bAnglesSet = false;
		s_bHandShots = false;
		return;
	}

	// B530: the gun's offset from the eye goes to the server in the command (impact_position[0] and [1], and
	// [2] as -( z + 100 ): negative, where the wheelchair's flag is positive); hl.dll's GetGunPosition fires from it
	s_bHandShots = false;
	if ( rc_vr_handshots->value && G.valid && s_bOwnView && !bHeadAim )
	{
		float gun[ 3 ];
		RcVrGunOrigin( gun );
		float off[ 3 ] = { gun[ 0 ] - s_rgGameEye[ 0 ], gun[ 1 ] - s_rgGameEye[ 1 ], gun[ 2 ] - s_rgGameEye[ 2 ] };
		float len = sqrtf( off[ 0 ] * off[ 0 ] + off[ 1 ] * off[ 1 ] + off[ 2 ] * off[ 2 ] );
		if ( len > 48 )
		{
			for ( int i = 0; i < 3; i++ )
				off[ i ] *= 48 / len;
		}
		cmd->impact_position[ 0 ] = off[ 0 ];
		cmd->impact_position[ 1 ] = off[ 1 ];
		cmd->impact_position[ 2 ] = -( off[ 2 ] + 100 );
		memcpy( s_rgHandOffset, off, sizeof( off ) );
		s_bHandShots = true;
	}

	gEngfuncs.SetViewAngles( aim );
	VectorCopy( aim, cmd->viewangles );
	VectorCopy( aim, s_rgLastSetAngles );
	s_bAnglesSet = true;
}

// ------------------------------------------------------------------------------------------------------------
// the swap: the 2D on a screen, the pointer, the submit, the window

static void RcVrScreenTransform( float m[ 3 ][ 4 ], bool bMenu )
{
	// the HUD hangs before the head; a menu stays where it was put
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	if ( bMenu )
	{
		if ( !s_bScreenPlaced )
		{
			// before the head, level, at the head's height
			float f[ 3 ] = { -hmd.m[ 0 ][ 2 ], 0, -hmd.m[ 2 ][ 2 ] };
			float len = sqrtf( f[ 0 ] * f[ 0 ] + f[ 2 ] * f[ 2 ] );
			if ( len < 0.01f )
			{
				f[ 0 ] = 0; f[ 2 ] = -1; len = 1;
			}
			f[ 0 ] /= len; f[ 2 ] /= len;
			float d = rc_vr_menu_dist->value;
			// columns: right, up, back (the screen faces the head)
			s_rgScreenPose[ 0 ][ 0 ] = -f[ 2 ]; s_rgScreenPose[ 1 ][ 0 ] = 0; s_rgScreenPose[ 2 ][ 0 ] = f[ 0 ];
			s_rgScreenPose[ 0 ][ 1 ] = 0; s_rgScreenPose[ 1 ][ 1 ] = 1; s_rgScreenPose[ 2 ][ 1 ] = 0;
			s_rgScreenPose[ 0 ][ 2 ] = -f[ 0 ]; s_rgScreenPose[ 1 ][ 2 ] = 0; s_rgScreenPose[ 2 ][ 2 ] = -f[ 2 ];
			s_rgScreenPose[ 0 ][ 3 ] = hmd.m[ 0 ][ 3 ] + f[ 0 ] * d;
			s_rgScreenPose[ 1 ][ 3 ] = hmd.m[ 1 ][ 3 ];
			s_rgScreenPose[ 2 ][ 3 ] = hmd.m[ 2 ][ 3 ] + f[ 2 ] * d;
			s_bScreenPlaced = true;
		}
		memcpy( m, s_rgScreenPose, sizeof( s_rgScreenPose ) );
		return;
	}
	s_bScreenPlaced = false;
	float d = rc_vr_hud_dist->value;
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 3; j++ )
			m[ i ][ j ] = hmd.m[ i ][ j ];
		m[ i ][ 3 ] = hmd.m[ i ][ 3 ] - hmd.m[ i ][ 2 ] * d;
	}
}

// the main hand's ray against the screen: u, v from its bottom left corner
static bool RcVrPointer( float m[ 3 ][ 4 ], float w, float h )
{
	RcVrHand_t &R = s_rgHand[ RcVrMainHand() ];
	if ( !R.valid )
		return false;
	float n[ 3 ] = { m[ 0 ][ 2 ], m[ 1 ][ 2 ], m[ 2 ][ 2 ] };
	float c[ 3 ] = { m[ 0 ][ 3 ], m[ 1 ][ 3 ], m[ 2 ][ 3 ] };
	float denom = n[ 0 ] * R.tfwd[ 0 ] + n[ 1 ] * R.tfwd[ 1 ] + n[ 2 ] * R.tfwd[ 2 ];
	if ( fabsf( denom ) < 1e-4f )
		return false;
	float t = ( ( c[ 0 ] - R.tpos[ 0 ] ) * n[ 0 ] + ( c[ 1 ] - R.tpos[ 1 ] ) * n[ 1 ] + ( c[ 2 ] - R.tpos[ 2 ] ) * n[ 2 ] ) / denom;
	if ( t < 0 )
		return false;
	float p[ 3 ], q[ 3 ];
	for ( int i = 0; i < 3; i++ )
	{
		p[ i ] = R.tpos[ i ] + R.tfwd[ i ] * t;
		q[ i ] = p[ i ] - c[ i ];
	}
	float x = q[ 0 ] * m[ 0 ][ 0 ] + q[ 1 ] * m[ 1 ][ 0 ] + q[ 2 ] * m[ 2 ][ 0 ];
	float y = q[ 0 ] * m[ 0 ][ 1 ] + q[ 1 ] * m[ 1 ][ 1 ] + q[ 2 ] * m[ 2 ][ 1 ];
	float u = x / w + 0.5f, v = y / h + 0.5f;
	if ( u < 0 || u > 1 || v < 0 || v > 1 )
		return false;
	s_flPointerU = u;
	s_flPointerV = v;
	memcpy( s_rgPointerHit, p, sizeof( p ) );
	return true;
}

// iOpaque: 0 the HUD, 1 a panel, 2 glass (s_pszVrFragment)
static void RcVrDrawScreen( float m[ 3 ][ 4 ], float w, float h, int iOpaque, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1, GLuint tex = 0 )
{
	float hw = w * 0.5f, hh = h * 0.5f;
	float corner[ 4 ][ 3 ];
	static const float s_rgSign[ 4 ][ 2 ] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	for ( int k = 0; k < 4; k++ )
		for ( int i = 0; i < 3; i++ )
			corner[ k ][ i ] = m[ i ][ 3 ] + m[ i ][ 0 ] * hw * s_rgSign[ k ][ 0 ] + m[ i ][ 1 ] * hh * s_rgSign[ k ][ 1 ];

	gl.glEnable( GL_TEXTURE_2D );
	gl.glBindTexture( GL_TEXTURE_2D, tex ? tex : s_texScreen );
	gl.glEnable( GL_BLEND );
	if ( s_iProgram )
	{
		rcgl.glUseProgram( s_iProgram );
		rcgl.glUniform1i( s_iProgTex, 0 );
		rcgl.glUniform1f( s_iProgOpaque, (float)iOpaque );
		rcgl.glUniform1f( s_iProgFade, 1.0f );
		gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
	}
	else if ( iOpaque )
		gl.glDisable( GL_BLEND );
	else
		gl.glBlendFunc( GL_ONE, GL_ONE );
	gl.glColor4f( 1, 1, 1, 1 );
	gl.glBegin( GL_QUADS );
	gl.glTexCoord2f( u0, v0 ); gl.glVertex3f( corner[ 0 ][ 0 ], corner[ 0 ][ 1 ], corner[ 0 ][ 2 ] );
	gl.glTexCoord2f( u1, v0 ); gl.glVertex3f( corner[ 1 ][ 0 ], corner[ 1 ][ 1 ], corner[ 1 ][ 2 ] );
	gl.glTexCoord2f( u1, v1 ); gl.glVertex3f( corner[ 2 ][ 0 ], corner[ 2 ][ 1 ], corner[ 2 ][ 2 ] );
	gl.glTexCoord2f( u0, v1 ); gl.glVertex3f( corner[ 3 ][ 0 ], corner[ 3 ][ 1 ], corner[ 3 ][ 2 ] );
	gl.glEnd();
	if ( s_iProgram )
		rcgl.glUseProgram( 0 );
	gl.glDisable( GL_TEXTURE_2D );
}

static void RcVrDrawHandMarker( const RcVrHand_t &hand, float len )
{
	gl.glBegin( GL_LINES );
	gl.glVertex3f( hand.tpos[ 0 ], hand.tpos[ 1 ], hand.tpos[ 2 ] );
	gl.glVertex3f( hand.tpos[ 0 ] + hand.tfwd[ 0 ] * len, hand.tpos[ 1 ] + hand.tfwd[ 1 ] * len, hand.tpos[ 2 ] + hand.tfwd[ 2 ] * len );
	gl.glEnd();
}

// the comfort vignette: the edges of the eye darkened while the sticks move or turn the player (rc_vr_vignette 0
// to 1, how far in it closes), round the eye's own centre (its projection is not centred)
static void RcVrVignette( int e )
{
	float k = rc_vr_vignette->value * s_flMotion;
	if ( k < 0.01f )
		return;
	if ( k > 1 ) k = 1;
	const float *tan = s_rgTan[ e ];
	float cx = -( tan[ 0 ] + tan[ 1 ] ) / ( tan[ 1 ] - tan[ 0 ] );
	float cy = -( tan[ 2 ] + tan[ 3 ] ) / ( tan[ 3 ] - tan[ 2 ] );
	float ri = 1.0f - 0.55f * k, ro = ri + 0.35f;
	gl.glMatrixMode( GL_PROJECTION );
	gl.glLoadIdentity();
	gl.glOrtho( -1, 1, -1, 1, -1, 1 );
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glLoadIdentity();
	gl.glDisable( GL_TEXTURE_2D );
	gl.glEnable( GL_BLEND );
	gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
	gl.glBegin( GL_QUAD_STRIP );
	for ( int i = 0; i <= 48; i++ )
	{
		float a = i * 2 * RCVR_PI / 48, c = cosf( a ), s = sinf( a );
		gl.glColor4f( 0, 0, 0, 0 );
		gl.glVertex3f( cx + c * ri, cy + s * ri, 0 );
		gl.glColor4f( 0, 0, 0, 1 );
		gl.glVertex3f( cx + c * ro, cy + s * ro, 0 );
	}
	gl.glEnd();
	gl.glBegin( GL_QUAD_STRIP );
	for ( int i = 0; i <= 48; i++ )
	{
		float a = i * 2 * RCVR_PI / 48, c = cosf( a ), s = sinf( a );
		gl.glVertex3f( cx + c * ro, cy + s * ro, 0 );
		gl.glVertex3f( cx + c * 4, cy + s * 4, 0 );
	}
	gl.glEnd();
}

// ------------------------------------------------------------------------------------------------------------
// B645: a lock's panel in the world

// where a point of tracking space is on a panel: from its bottom left corner (0 to 1), and metres in front of it
static void RcVrOnPanel( const float m[ 3 ][ 4 ], float w, float h, const float *p, float &u, float &v, float &z )
{
	float q[ 3 ] = { p[ 0 ] - m[ 0 ][ 3 ], p[ 1 ] - m[ 1 ][ 3 ], p[ 2 ] - m[ 2 ][ 3 ] };
	u = ( q[ 0 ] * m[ 0 ][ 0 ] + q[ 1 ] * m[ 1 ][ 0 ] + q[ 2 ] * m[ 2 ][ 0 ] ) / w + 0.5f;
	v = ( q[ 0 ] * m[ 0 ][ 1 ] + q[ 1 ] * m[ 1 ][ 1 ] + q[ 2 ] * m[ 2 ][ 1 ] ) / h + 0.5f;
	z = q[ 0 ] * m[ 0 ][ 2 ] + q[ 1 ] * m[ 1 ][ 2 ] + q[ 2 ] * m[ 2 ][ 2 ];
}

static float RcVrObjectHeight( void )
{
	return s_Object.width * s_Object.h / ( s_Object.w > 1 ? s_Object.w : 1 );
}

// a line that stops at the world and its brushes; the boxes round models, seen or not, are gone through
static pmtrace_t *RcVrWallLine( float *start, float *end )
{
	int skip = -1;
	pmtrace_t *tr;
	for ( int i = 0; ; i++ )
	{
		tr = gEngfuncs.PM_TraceLine( start, end, PM_TRACELINE_PHYSENTSONLY | PM_STUDIO_IGNORE, 2, skip );
		physent_t *pe = tr->fraction < 1 && tr->ent > 0 ? gEngfuncs.pEventAPI->EV_GetPhysent( tr->ent ) : NULL;
		if ( !pe || pe->solid == SOLID_BSP || i == 3 )
			return tr;
		skip = tr->ent;
	}
}

// what the player used: the thing of a small size on the line of the hand (as the server's, B646) or of the eyes, else
// what they look at
static bool RcVrObjectPlace( float *at )
{
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	float t[ 3 ] = { -hmd.m[ 0 ][ 2 ], -hmd.m[ 1 ][ 2 ], -hmd.m[ 2 ][ 2 ] }, eyes[ 3 ];
	RcVrDirToGame( t, eyes, s_flBaseYaw );
	bool bAny = false;
	for ( int l = 0; l < 2; l++ )
	{
		if ( !l && !s_rgHand[ s_iAim ].valid )
			continue;
		const float *dir = l ? eyes : s_rgHand[ s_iAim ].fwd;
		float start[ 3 ], end[ 3 ];
		if ( l )
		{
			VectorCopy( s_rgHeadGame, start );
		}
		else
			RcVrGunOrigin( start );
		for ( int i = 0; i < 3; i++ )
			end[ i ] = start[ i ] + dir[ i ] * 110;
		pmtrace_t *tr = RcVrWallLine( start, end );
		if ( tr->fraction >= 1 || tr->startsolid )
			continue;
		// a small brush entity there (the lock's button): its middle
		float hit[ 3 ];
		VectorCopy( tr->endpos, hit );
		for ( int e = 1; e < 2048; e++ )
		{
			cl_entity_t *ent = gEngfuncs.GetEntityByIndex( e );
			if ( !ent || !ent->model || ent->model->type != mod_brush )
				continue;
			int i;
			for ( i = 0; i < 3; i++ )
			{
				float lo = ent->curstate.origin[ i ] + ent->model->mins[ i ], hi = ent->curstate.origin[ i ] + ent->model->maxs[ i ];
				if ( hi - lo > 48 || hit[ i ] < lo - 2 || hit[ i ] > hi + 2 )
					break;
				at[ i ] = ( lo + hi ) * 0.5f;
			}
			if ( i == 3 )
				return true;
		}
		if ( l )
		{
			VectorCopy( hit, at );
			bAny = true;
		}
	}
	return bAny;
}

// the panel on the line from the eyes to the lock, facing them: right before the lock when it is near, else as far as
// a hand reaches; none in sight (the phone out of the pocket): before the player, a little down
static void RcVrPlaceObject( void )
{
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	const float scale = rc_vr_scale->value, w = s_Object.width, h = RcVrObjectHeight();
	float at[ 3 ] = { 0, 0, 0 }, d[ 3 ] = { -hmd.m[ 0 ][ 2 ], -hmd.m[ 1 ][ 2 ], -hmd.m[ 2 ][ 2 ] }, dist = 0.45f, up = 0;
	const bool bLock = s_Object.kind != RCVP_PHONE && RcVrObjectPlace( at );
	if ( bLock )
	{
		float g[ 3 ] = { at[ 0 ] - s_rgHeadGame[ 0 ], at[ 1 ] - s_rgHeadGame[ 1 ], at[ 2 ] - s_rgHeadGame[ 2 ] };
		RcVrDirToTracking( g, d, s_flBaseYaw );
		dist = sqrtf( d[ 0 ] * d[ 0 ] + d[ 1 ] * d[ 1 ] + d[ 2 ] * d[ 2 ] ) / scale - 0.03f;
		if ( dist > 0.5f ) dist = 0.5f;
		if ( dist < 0.4f ) dist = 0.4f;
	}
	float flat = sqrtf( d[ 0 ] * d[ 0 ] + d[ 2 ] * d[ 2 ] );
	if ( flat < 0.001f )
		d[ 0 ] = 0, d[ 2 ] = -1, flat = 1;
	// between 20 and 45 degrees down: at the height of the eyes the arm gets tired and the hand hides the keys
	// (the computer has its keyboard there)
	up = bLock ? d[ 1 ] / flat : -0.36f;
	const float most = s_Object.iKeys == RCVK_KEYBOARD ? -0.1f : s_Object.iKeys == RCVK_DIALS ? -0.62f : s_Object.kind == RCVP_FUSES ? -0.8f : -0.36f;	// (the padlock is over its buttons, the fuses over theirs)
	if ( up > most ) up = most;
	if ( up < -1 ) up = -1;
	const float len = sqrtf( 1 + up * up ), f[ 3 ] = { d[ 0 ] / flat / len, up / len, d[ 2 ] / flat / len };
	const float r[ 3 ] = { -d[ 2 ] / flat, 0, d[ 0 ] / flat };
	const float u[ 3 ] = { r[ 1 ] * f[ 2 ] - r[ 2 ] * f[ 1 ], r[ 2 ] * f[ 0 ] - r[ 0 ] * f[ 2 ], r[ 0 ] * f[ 1 ] - r[ 1 ] * f[ 0 ] };

	// nearer when a corner would be in a wall
	for ( int c = 0; c < 4; c++ )
	{
		float t[ 3 ], g[ 3 ], start[ 3 ], end[ 3 ];
		for ( int i = 0; i < 3; i++ )
			t[ i ] = f[ i ] * dist + r[ i ] * w * ( c & 1 ? 0.5f : -0.5f ) + u[ i ] * h * ( c & 2 ? 0.5f : -0.5f );
		RcVrDirToGame( t, g, s_flBaseYaw );
		VectorCopy( s_rgHeadGame, start );
		for ( int i = 0; i < 3; i++ )
			end[ i ] = start[ i ] + g[ i ] * scale * 1.04f;
		pmtrace_t *tr = RcVrWallLine( start, end );
		if ( !tr->startsolid && tr->fraction < 1 )
			dist *= tr->fraction;
	}
	if ( dist < 0.25f )
		dist = 0.25f;
	if ( rc_vr_debug->value )
		gEngfuncs.Con_Printf( "ReCoF VR: panel %d, lock %d at %.0f %.0f %.0f, %.2f m away, %.0f %.0f %.0f %.0f in the window\n", s_Object.kind, bLock, at[ 0 ], at[ 1 ], at[ 2 ], dist,
			s_Object.x, s_Object.y, s_Object.w, s_Object.h );

	for ( int i = 0; i < 3; i++ )
	{
		s_rgObjectPose[ i ][ 0 ] = r[ i ];
		s_rgObjectPose[ i ][ 1 ] = u[ i ];
		s_rgObjectPose[ i ][ 2 ] = -f[ i ];
		s_rgObjectPose[ i ][ 3 ] = hmd.m[ i ][ 3 ] + f[ i ] * dist;
	}

	// B647: the keyboard from the bottom of the screen towards the player, 50 degrees flatter
	if ( s_Object.kind == RCVP_COMPUTER )
	{
		const float a = 50 * RCVR_PI / 180, ca = cosf( a ), sa = sinf( a ), kh = 0.46f * RCVK_H / RCVK_W;
		for ( int i = 0; i < 3; i++ )
		{
			float ku = u[ i ] * ca + f[ i ] * sa, kb = -f[ i ] * ca + u[ i ] * sa;
			s_rgKeysPose[ i ][ 0 ] = r[ i ];
			s_rgKeysPose[ i ][ 1 ] = ku;
			s_rgKeysPose[ i ][ 2 ] = kb;
			s_rgKeysPose[ i ][ 3 ] = s_rgObjectPose[ i ][ 3 ] - u[ i ] * ( h * 0.5f + 0.015f ) - f[ i ] * 0.03f - ku * kh * 0.5f;
		}
		if ( s_Object.iKeys )
			RcVrKeys_Open();
	}

	// B648: the padlock stands on its buttons, looking at the eyes: the place of its dials
	if ( s_Object.kind == RCVP_PADLOCK )
	{
		const float l = sqrtf( 1 + 0.25f * 0.25f ), pf[ 3 ] = { d[ 0 ] / flat / l, -0.25f / l, d[ 2 ] / flat / l };
		const float pu[ 3 ] = { r[ 1 ] * pf[ 2 ] - r[ 2 ] * pf[ 1 ], r[ 2 ] * pf[ 0 ] - r[ 0 ] * pf[ 2 ], r[ 0 ] * pf[ 1 ] - r[ 1 ] * pf[ 0 ] };
		for ( int i = 0; i < 3; i++ )
		{
			s_rgKeysPose[ i ][ 0 ] = r[ i ];
			s_rgKeysPose[ i ][ 1 ] = pu[ i ];
			s_rgKeysPose[ i ][ 2 ] = -pf[ i ];
			s_rgKeysPose[ i ][ 3 ] = s_rgObjectPose[ i ][ 3 ] + u[ i ] * ( h * 0.5f + 0.01f ) + pu[ i ] * ( RCVK_PAD_BOTTOM - RCVK_PAD_DIALS ) * RCVK_PAD_UNIT;
		}
	}
}

// the open panel, put in its place when it opens
static void RcVrObject( bool bWorld )
{
	const int was = s_Object.kind;
	if ( !bWorld || !s_bCursorMode || !RcVrHmdValid() || RcVrGameUIVisible() || RcRml_VrVisible() )
	{
		// under a menu it waits where it is
		if ( !bWorld || !s_bCursorMode )
			s_iObjectWas = RCVP_NONE;
		s_Object.kind = RCVP_NONE;
		return;
	}
	if ( RcVrPanel_Find( s_Object ) == RCVP_PADLOCK && !s_bOwnView )
		s_Object.kind = RCVP_NONE;						// a server that shows its camera's view
	if ( s_Object.kind == RCVP_NONE )
		s_iObjectWas = RCVP_NONE;
	else if ( s_Object.kind != s_iObjectWas || !s_bScreenPlaced )
	{
		s_iObjectWas = s_Object.kind;
		s_bScreenPlaced = true;
		RcVrPlaceObject();
	}
	if ( !was || !s_Object.kind )
		s_bFinger = s_bFingerDown = false;
}

// the window's pointer from a place on the panel
static void RcVrObjectPointer( float u, float v, int w, int h )
{
	s_flPointerU = ( s_Object.x + u * s_Object.w ) / w;
	s_flPointerV = 1 - ( s_Object.y + ( 1 - v ) * s_Object.h ) / h;
}

// the fingertips: one that goes through the panel, or the keyboard, from its front presses there until it is out again
static void RcVrFingertips( int w, int h )
{
	static float s_rgflZ[ 2 ][ 2 ];					// of each hand before each of the two
	static int s_rgiIn[ 2 ] = { -1, -1 };			// what each hand is pressing: 0 the panel, 1 the keyboard
	static float s_rgflAt[ 2 ][ 2 ];				// and where
	static int s_iLast;								// the hand that pressed last
	const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
	const float ph = RcVrObjectHeight(), kw = s_Object.keysW, kh = s_Object.keysH;
	int near_ = -1, nearOn = 0;
	float best = 0.09f, nu = 0, nv = 0;
	for ( int i = 0; i < 2; i++ )
	{
		float tip[ 3 ], t[ 3 ], u, v, z;
		if ( !s_rgHand[ i ].valid || !RcVrHands_Tip( i, tip ) )
		{
			s_rgflZ[ i ][ 0 ] = s_rgflZ[ i ][ 1 ] = -1;
			if ( s_rgiIn[ i ] == 0 )
				s_bFingerDown = false;
			s_rgiIn[ i ] = -1;
			continue;
		}
		for ( int k = 0; k < 3; k++ )
			tip[ k ] -= s_rgHeadGame[ k ];
		RcVrDirToTracking( tip, t, s_flBaseYaw );
		for ( int k = 0; k < 3; k++ )
			t[ k ] = hmd.m[ k ][ 3 ] + t[ k ] / rc_vr_scale->value;
		// (the panel closed under the finger: nothing is pressed any more)
		if ( ( s_rgiIn[ i ] == 0 && !s_bFingerDown ) || ( s_rgiIn[ i ] == 1 && !s_Object.iKeys ) )
			s_rgiIn[ i ] = -1;
		bool bAway = false;							// off the panel, on the keyboard's side
		for ( int on = 0; on < ( s_Object.iKeys ? 2 : 1 ); on++ )
		{
			if ( on )
				RcVrOnPanel( s_rgKeysPose, kw, kh, t, u, v, z );
			else
				RcVrOnPanel( s_rgObjectPose, s_Object.width, ph, t, u, v, z );
			if ( !on )
				bAway = s_Object.iKeys == RCVK_DIALS ? v > 1 : v < 0;
			if ( !on || bAway )
			{
				s_rgTipAt[ i ][ 0 ] = u * ( on ? kw : s_Object.width );
				s_rgTipAt[ i ][ 1 ] = v * ( on ? kh : ph );
				s_rgTipAt[ i ][ 2 ] = z;
			}
			const bool bOn = u >= 0 && u <= 1 && v >= 0 && v <= 1;
			float &was = s_rgflZ[ i ][ on ];
			if ( s_rgiIn[ i ] == on )
			{
				// it stays where it went in, so that a hand that slides a little still presses that key
				if ( z > 0.008f || z < -0.12f || u < -0.1f || u > 1.1f || v < -0.1f || v > 1.1f )
				{
					s_rgiIn[ i ] = -1;
					if ( !on )
						s_bFingerDown = false;
				}
			}
			else if ( s_rgiIn[ i ] < 0 && bOn && z <= 0 && was > 0 && was < 0.3f && ( on || s_rgiIn[ !i ] != 0 ) )
			{
				s_rgiIn[ i ] = on;
				s_rgflAt[ i ][ 0 ] = u;
				s_rgflAt[ i ][ 1 ] = v;
				s_iLast = i;
				RcVrBuzz( i, 2500 );
				if ( !on )
					s_bFingerDown = true;
				else
				{
					s_iKey = RcVrKeys_At( s_Object.iKeys, u, v, s_rgKeyAt );
					RcVrKeys_Press( s_iKey );
					if ( rc_vr_debug->value )
						gEngfuncs.Con_Printf( "ReCoF VR: hand %d, key %d at %.3f %.3f\n", i, s_iKey, u, v );
					s_flKeyLit = gEngfuncs.GetClientTime() + 0.15f;
				}
			}
			if ( bOn && z > 0 && z < best )
			{
				best = z;
				near_ = i;
				nearOn = on;
				nu = u;
				nv = v;
			}
			was = z;
		}
	}
	// what is shown: a press on the panel, a finger that is coming, the last key
	int press = s_rgiIn[ 0 ] == 0 ? 0 : s_rgiIn[ 1 ] == 0 ? 1 : near_ >= 0 ? -1 : s_rgiIn[ s_iLast ] >= 0 ? s_iLast : s_rgiIn[ !s_iLast ] >= 0 ? !s_iLast : -1;
	s_bFinger = press >= 0 || near_ >= 0;
	if ( !s_bFinger )
		return;
	if ( press >= 0 )
	{
		nearOn = s_rgiIn[ press ];
		nu = s_rgflAt[ press ][ 0 ];
		nv = s_rgflAt[ press ][ 1 ];
	}
	if ( nearOn )
		s_iKey = RcVrKeys_At( s_Object.iKeys, nu, nv, s_rgKeyAt );
	else
		RcVrObjectPointer( nu, nv, w, h );
}

static void RcVrDrawObject( int e )
{
	if ( s_Object.kind == RCVP_PADLOCK && s_PadEnt.model && s_PadEnt.curstate.body )
		return;											// B648: it is open, and the level fades out
	// the eye's depth, as the engine drew it (its near plane is the wrapper's 2 units), hides what a hand is before
	const float n = 2 / rc_vr_scale->value, f = 8192 / rc_vr_scale->value;
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glFrustum( s_rgTan[ e ][ 0 ] * n, s_rgTan[ e ][ 1 ] * n, s_rgTan[ e ][ 2 ] * n, s_rgTan[ e ][ 3 ] * n, n, f );
	gl.glDepthRange( s_rgDepthRange[ 0 ], s_rgDepthRange[ 0 ] + ( s_rgDepthRange[ 1 ] - s_rgDepthRange[ 0 ] ) * RCVR_FRONT );
	gl.glDepthFunc( GL_LEQUAL );
	gl.glDepthMask( GL_FALSE );
	gl.glEnable( GL_DEPTH_TEST );
	const float w = (float)s_iScreenW, h = (float)s_iScreenH;
	RcVrDrawScreen( s_rgObjectPose, s_Object.width, RcVrObjectHeight(), s_Object.iOpaque, s_Object.x / w, 1 - ( s_Object.y + s_Object.h ) / h,
		( s_Object.x + s_Object.w ) / w, 1 - s_Object.y / h );
	if ( s_Object.iKeys )
	{
		const float kw = s_Object.keysW, kh = s_Object.keysH;
		if ( s_Object.iKeys == RCVK_KEYBOARD && !s_texKeys )
		{
			unsigned char *bits = new unsigned char[ RCVK_W * RCVK_H * 4 ];
			memset( bits, 128, RCVK_W * RCVK_H * 4 );
			RcVrKeys_Picture( bits );
			s_texKeys = RcVrTexName();
			gl.glBindTexture( GL_TEXTURE_2D, s_texKeys );
			gl.glTexParameteri( GL_TEXTURE_2D, 0x8191 /* GL_GENERATE_MIPMAP */, GL_TRUE );
			gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
			gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
			gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
			gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			gl.glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, RCVK_W, RCVK_H, 0, 0x80E1 /* GL_BGRA */, GL_UNSIGNED_BYTE, bits );
			delete[] bits;
		}
		if ( s_Object.iKeys == RCVK_KEYBOARD )
			RcVrDrawScreen( s_rgKeysPose, kw, kh, 1, 0, 0, 1, 1, s_texKeys );
		if ( s_iKey >= 0 )
		{
			// the key under the finger or the laser, seen through the hand that is over it
			gl.glDisable( GL_TEXTURE_2D );
			gl.glDisable( GL_DEPTH_TEST );
			const bool bLit = gEngfuncs.GetClientTime() < s_flKeyLit;
			gl.glEnable( GL_BLEND );
			gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
			gl.glColor4f( 1, bLit ? 0.8f : 0.45f, 0.25f, bLit ? 0.7f : 0.35f );
			gl.glBegin( GL_QUADS );
			for ( int k = 0; k < 4; k++ )
			{
				float x = ( s_rgKeyAt[ k == 1 || k == 2 ? 2 : 0 ] - 0.5f ) * kw, y = ( s_rgKeyAt[ k >= 2 ? 3 : 1 ] - 0.5f ) * kh, p[ 3 ];
				for ( int i = 0; i < 3; i++ )
					p[ i ] = s_rgKeysPose[ i ][ 3 ] + s_rgKeysPose[ i ][ 0 ] * x + s_rgKeysPose[ i ][ 1 ] * y + s_rgKeysPose[ i ][ 2 ] * 0.0005f;
				gl.glVertex3f( p[ 0 ], p[ 1 ], p[ 2 ] );
			}
			gl.glEnd();
		}
	}
	gl.glDisable( GL_DEPTH_TEST );
	gl.glPopMatrix();
	gl.glMatrixMode( GL_MODELVIEW );

	// where the finger is over, seen through the hand
	if ( s_bFinger && s_iKey < 0 )
	{
		float u = ( s_flPointerU * w - s_Object.x ) / s_Object.w - 0.5f, v = 0.5f - ( ( 1 - s_flPointerV ) * h - s_Object.y ) / s_Object.h, p[ 3 ];
		for ( int i = 0; i < 3; i++ )
			p[ i ] = s_rgObjectPose[ i ][ 3 ] + s_rgObjectPose[ i ][ 0 ] * u * s_Object.width + s_rgObjectPose[ i ][ 1 ] * v * RcVrObjectHeight();
		gl.glEnable( GL_BLEND );
		gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
		s_gl.PointSize( s_bFingerDown ? 16.0f : 11.0f );
		gl.glColor4f( 1, s_bFingerDown ? 0.75f : 0.3f, 0.2f, s_bFingerDown ? 1.0f : 0.8f );
		gl.glBegin( GL_POINTS );
		gl.glVertex3f( p[ 0 ], p[ 1 ], p[ 2 ] );
		gl.glEnd();
	}
}

static void RcVrDrawOverlays( int e, float screen[ 3 ][ 4 ], float sw, float sh, bool bMenu, bool bWorld )
{
	s_gl.BindFramebuffer( GL_FRAMEBUFFER, s_rgFbo[ e ] );
	gl.glViewport( 0, 0, s_iEyeW, s_iEyeH );

	if ( bWorld && !bMenu )
	{
		gl.glDisable( GL_DEPTH_TEST );
		gl.glDisable( GL_CULL_FACE );
		gl.glDisable( GL_ALPHA_TEST );
		gl.glDisable( GL_FOG );
		RcVrVignette( e );
	}

	if ( !bWorld )
	{
		// no level: a dark room
		gl.glClearColor( 0.02f, 0.02f, 0.025f, 1 );
		gl.glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );
	}

	const float n = 0.05f, f = 100.0f;
	gl.glMatrixMode( GL_PROJECTION );
	gl.glLoadIdentity();
	gl.glFrustum( s_rgTan[ e ][ 0 ] * n, s_rgTan[ e ][ 1 ] * n, s_rgTan[ e ][ 2 ] * n, s_rgTan[ e ][ 3 ] * n, n, f );
	gl.glMatrixMode( GL_MODELVIEW );
	vr::HmdMatrix34_t eye;
	RcVrMul34( s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking, s_rgEyeToHead[ e ], eye );
	float view[ 16 ];
	RcVrViewMatrix( eye, view );
	gl.glLoadMatrixf( view );

	gl.glDisable( GL_DEPTH_TEST );
	gl.glDisable( GL_CULL_FACE );
	gl.glDisable( GL_ALPHA_TEST );
	gl.glDisable( GL_FOG );

	// B633: the VR menu's page, and everything on its map, is glass in the street or in the paused game
	if ( s_Object.kind != RCVP_NONE )
		RcVrDrawObject( e );
	else
		RcVrDrawScreen( screen, sw, sh, !bMenu ? 0 : bWorld && ( RcVrMenu_Level() || RcRml_VrVisible() ) ? 2 : 1 );

	gl.glDisable( GL_TEXTURE_2D );
	gl.glEnable( GL_BLEND );
	gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );

	// the pointer on the screen, else the hands in a menu
	if ( s_bPointerOnScreen && !s_bFinger && s_rgHand[ RcVrMainHand() ].valid )
	{
		s_gl.LineWidth( 3 );
		gl.glColor4f( 0.9f, 0.15f, 0.1f, 0.8f );
		gl.glBegin( GL_LINES );
		gl.glVertex3f( s_rgHand[ RcVrMainHand() ].tpos[ 0 ], s_rgHand[ RcVrMainHand() ].tpos[ 1 ], s_rgHand[ RcVrMainHand() ].tpos[ 2 ] );
		gl.glVertex3f( s_rgPointerHit[ 0 ], s_rgPointerHit[ 1 ], s_rgPointerHit[ 2 ] );
		gl.glEnd();
		s_gl.PointSize( 9 );
		gl.glColor4f( 1, 0.3f, 0.2f, 1 );
		gl.glBegin( GL_POINTS );
		gl.glVertex3f( s_rgPointerHit[ 0 ], s_rgPointerHit[ 1 ], s_rgPointerHit[ 2 ] );
		gl.glEnd();
	}
	else if ( !bWorld )
	{
		s_gl.LineWidth( 3 );
		gl.glColor4f( 0.8f, 0.8f, 0.8f, 0.7f );
		for ( int h = 0; h < 2; h++ )
		{
			if ( s_rgHand[ h ].valid )
				RcVrDrawHandMarker( s_rgHand[ h ], 0.12f );
		}
	}

	// where the gun points, a small dot in the world
	if ( bWorld && !bMenu && s_bAimPoint && s_bOwnView && !s_bCursorMode )
	{
		float t[ 3 ], g[ 3 ] = { s_rgAimPoint[ 0 ] - s_rgHeadGame[ 0 ], s_rgAimPoint[ 1 ] - s_rgHeadGame[ 1 ], s_rgAimPoint[ 2 ] - s_rgHeadGame[ 2 ] };
		RcVrDirToTracking( g, t, s_flBaseYaw );
		const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
		float scale = rc_vr_scale->value;
		float dist = sqrtf( t[ 0 ] * t[ 0 ] + t[ 1 ] * t[ 1 ] + t[ 2 ] * t[ 2 ] ) / scale;
		s_gl.PointSize( dist > 6 ? 3.0f : 5.0f );
		gl.glColor4f( 0.95f, 0.1f, 0.05f, 0.85f );
		gl.glBegin( GL_POINTS );
		gl.glVertex3f( hmd.m[ 0 ][ 3 ] + t[ 0 ] / scale, hmd.m[ 1 ][ 3 ] + t[ 1 ] / scale, hmd.m[ 2 ][ 3 ] + t[ 2 ] / scale );
		gl.glEnd();
	}
}

static void RcVrMirror( void )
{
	// the left eye to the window, cropped to the window's shape round where the eye looks straight ahead (its picture
	// reaches further out than in), so the HUD and the panels are in the middle
	int w, h;
	RcVrWindowSize( w, h );
	gl.glViewport( 0, 0, w, h );
	gl.glMatrixMode( GL_PROJECTION );
	gl.glLoadIdentity();
	gl.glOrtho( 0, 1, 0, 1, -1, 1 );
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glLoadIdentity();
	gl.glDisable( GL_BLEND );
	gl.glEnable( GL_TEXTURE_2D );
	gl.glBindTexture( GL_TEXTURE_2D, s_rgEyeTex[ 0 ] );
	const float *tan = s_rgTan[ 0 ];
	float tw = min( fabsf( tan[ 0 ] ), fabsf( tan[ 1 ] ) ), th = min( fabsf( tan[ 2 ] ), fabsf( tan[ 3 ] ) );
	if ( tw * h > th * w )
		tw = th * w / h;
	else
		th = tw * h / w;
	float u0 = ( -tw - tan[ 0 ] ) / ( tan[ 1 ] - tan[ 0 ] ), u1 = ( tw - tan[ 0 ] ) / ( tan[ 1 ] - tan[ 0 ] );
	float v0 = ( -th - tan[ 2 ] ) / ( tan[ 3 ] - tan[ 2 ] ), v1 = ( th - tan[ 2 ] ) / ( tan[ 3 ] - tan[ 2 ] );
	gl.glColor4f( 1, 1, 1, 1 );
	gl.glBegin( GL_QUADS );
	gl.glTexCoord2f( u0, v0 ); gl.glVertex3f( 0, 0, 0 );
	gl.glTexCoord2f( u1, v0 ); gl.glVertex3f( 1, 0, 0 );
	gl.glTexCoord2f( u1, v1 ); gl.glVertex3f( 1, 1, 0 );
	gl.glTexCoord2f( u0, v1 ); gl.glVertex3f( 0, 1, 0 );
	gl.glEnd();
	gl.glDisable( GL_TEXTURE_2D );
}

static void __stdcall RcVrSwap( HDC hDC )
{
	if ( !s_bActive )
		return;
	RcVrPollEvents();
	if ( !s_bActive )
		return;
	if ( !s_hWnd )
		s_hWnd = WindowFromDC( hDC );
	if ( !RcVrMakeGL() )
		return;

	if ( s_bEyesDrawn )
		RcVrResolve();	// when HUD_Redraw did not run after the eyes
	RcVrUnbindEye();

	// GL state the engine and the client expect back
	GLint iTex = 0, iActive = GL_TEXTURE0, iProgram = 0;
	gl.glGetIntegerv( GL_TEXTURE_BINDING_2D, &iTex );
	gl.glGetIntegerv( GL_ACTIVE_TEXTURE, &iActive );
	if ( s_iProgram )
		gl.glGetIntegerv( GL_CURRENT_PROGRAM, &iProgram );
	gl.glPushAttrib( GL_ALL_ATTRIB_BITS );
	if ( s_gl.ActiveTexture )
	{
		// the other texture units off for the overlays (glPopAttrib puts their enables back)
		for ( int u = 3; u >= 1; u-- )
		{
			s_gl.ActiveTexture( GL_TEXTURE0 + u );
			gl.glDisable( GL_TEXTURE_2D );
		}
		s_gl.ActiveTexture( GL_TEXTURE0 );
	}
	gl.glMatrixMode( GL_TEXTURE );
	gl.glPushMatrix();
	gl.glLoadIdentity();
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPushMatrix();
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPushMatrix();
	if ( s_iProgram )
		rcgl.glUseProgram( 0 );
	gl.glTexEnvf( GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE );
	gl.glDisable( GL_SCISSOR_TEST );
	gl.glDisable( GL_STENCIL_TEST );
	gl.glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	gl.glDepthMask( GL_TRUE );

	// the window's 2D into the screen texture
	int w, h;
	RcVrWindowSize( w, h );
	gl.glBindTexture( GL_TEXTURE_2D, s_texScreen );
	if ( w != s_iScreenW || h != s_iScreenH )
	{
		gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
		gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
		gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		gl.glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		gl.glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
		s_iScreenW = w;
		s_iScreenH = h;
	}
	gl.glReadBuffer( GL_BACK );
	gl.glCopyTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h );

	bool bWorld = s_bEyesDrawn;
	if ( s_bNullPass )
	{
		// B633: HUD_Redraw, which ends the eyes' passes, does not run under GameUI
		s_bNullPass = false;
		s_bSecondEye = false;
		g_DrawHeadShied = 0;
	}
	if ( bWorld && !s_bInputThisFrame )
		s_bCursorMode = RcIN_MouseFree() != 0;	// B633: paused, CL_CreateMove does not say it: a page opened or closed
	bool bMenu = !bWorld || s_bCursorMode;
	if ( !bWorld )
		s_bCursorMode = true;
	RcVrObject( bWorld );

	if ( RcVrHmdValid() )
	{
		float screen[ 3 ][ 4 ];
		float sw = bMenu ? rc_vr_menu_width->value : rc_vr_hud_width->value;
		float sh = sw * h / ( w > 0 ? w : 1 );
		RcVrScreenTransform( screen, bMenu );

		// the hands for the menu pointer (no view ran without a level)
		if ( !bWorld )
		{
			const vr::HmdMatrix34_t &hmd = s_rgPoses[ vr::k_unTrackedDeviceIndex_Hmd ].mDeviceToAbsoluteTracking;
			float head[ 3 ] = { hmd.m[ 0 ][ 3 ], hmd.m[ 1 ][ 3 ], hmd.m[ 2 ][ 3 ] };
			float zero[ 3 ] = { 0, 0, 0 };
			RcVrUpdateHand( 0, zero, head, 0 );
			RcVrUpdateHand( 1, zero, head, 0 );
		}
		else if ( !s_bInputThisFrame )
		{
			// a level without CL_CreateMove this frame (paused): the hands from this frame's poses
			RcVrUpdateBody( s_rgGameEye, s_flBaseYaw, s_bOwnView );
		}

		if ( s_Object.kind != RCVP_NONE )
		{
			s_iKey = -1;
			RcVrFingertips( w, h );
			const float u = s_flPointerU, v = s_flPointerV;
			if ( s_bFinger )
				s_bPointerOnScreen = true;
			else if ( ( s_bPointerOnScreen = RcVrPointer( s_rgObjectPose, s_Object.width, RcVrObjectHeight() ) ) )
				RcVrObjectPointer( s_flPointerU, s_flPointerV, w, h );
			else if ( s_Object.iKeys && ( s_bPointerOnScreen = RcVrPointer( s_rgKeysPose, s_Object.keysW, s_Object.keysH ) ) )
			{
				// the laser on a key: the window's mouse stays where it was
				s_iKey = RcVrKeys_At( s_Object.iKeys, s_flPointerU, s_flPointerV, s_rgKeyAt );
				s_flPointerU = u;
				s_flPointerV = v;
			}
		}
		else
			s_bPointerOnScreen = s_bCursorMode && RcVrPointer( screen, sw, sh );
		if ( s_bPointerOnScreen && s_hWnd )
		{
			RECT rc;
			GetClientRect( s_hWnd, &rc );
			POINT pt = { (LONG)( s_flPointerU * ( rc.right - rc.left ) ), (LONG)( ( 1 - s_flPointerV ) * ( rc.bottom - rc.top ) ) };

			// the menus read the position from the window's mouse messages (VGUI1) or from the cursor (VGUI2)
			static LONG s_iLastX = -1, s_iLastY = -1;
			if ( pt.x != s_iLastX || pt.y != s_iLastY )
			{
				s_iLastX = pt.x;
				s_iLastY = pt.y;
				PostMessageA( s_hWnd, WM_MOUSEMOVE, s_bMouseDown ? MK_LBUTTON : 0, MAKELPARAM( pt.x, pt.y ) );
			}
			if ( GetForegroundWindow() == s_hWnd )
			{
				ClientToScreen( s_hWnd, &pt );
				SetCursorPos( pt.x, pt.y );
			}
		}

		// no level (the main menu, a load): CL_CreateMove does not run, the pointer clicks from here
		if ( !s_bInputThisFrame )
		{
			RcVrReadControllers();
			RcVrHoldMask( s_bCursorMode );
			RcVrPointerInput();
		}

		for ( int e = 0; e < 2; e++ )
			RcVrDrawOverlays( e, screen, sw, sh, bMenu, bWorld );
		s_gl.BindFramebuffer( GL_FRAMEBUFFER, 0 );

		for ( int e = 0; e < 2; e++ )
		{
			vr::Texture_t tex = { (void *)(uintptr_t)s_rgEyeTex[ e ], vr::TextureType_OpenGL, vr::ColorSpace_Gamma };
			vr::EVRCompositorError err = s_pComp->Submit( e ? vr::Eye_Right : vr::Eye_Left, &tex );
			static int s_iSubmitErrors;
			if ( err != vr::VRCompositorError_None && ( s_iSubmitErrors++ < 3 || rc_vr_debug->value ) )
				gEngfuncs.Con_Printf( "ReCoF VR: submitting eye %d failed (compositor error %d)\n", e, (int)err );
		}
	}

	// the window: the left eye, which has the HUD or the panel in it already (B634: the 2D was drawn once more over it,
	// so a stream showed the HUD twice), or the flat window when no eye was drawn
	if ( rc_vr_mirror->value )
	{
		RcVrMirror();
		if ( !bWorld || !RcVrHmdValid() )
		{
			gl.glEnable( GL_TEXTURE_2D );
			float m[ 3 ][ 4 ] = { { 1, 0, 0, 0.5f }, { 0, 1, 0, 0.5f }, { 0, 0, 1, 0 } };
			RcVrDrawScreen( m, 1, 1, 1 );
		}
	}

	gl.glMatrixMode( GL_TEXTURE );
	gl.glPopMatrix();
	gl.glMatrixMode( GL_PROJECTION );
	gl.glPopMatrix();
	gl.glMatrixMode( GL_MODELVIEW );
	gl.glPopMatrix();
	gl.glPopAttrib();
	if ( s_iProgram )
		rcgl.glUseProgram( iProgram );
	gl.glBindTexture( GL_TEXTURE_2D, iTex );
	if ( s_gl.ActiveTexture )
		s_gl.ActiveTexture( iActive );

	if ( rc_vr_debug->value )
	{
		static int s_iFrames;
		static float s_flNext;
		float now = gEngfuncs.GetClientTime();
		s_iFrames++;
		if ( now >= s_flNext || now < s_flNext - 2 )
		{
			gEngfuncs.Con_Printf( "ReCoF VR: %d pictures/s, %s, hands %s %s, %s%s, turn %.0f, right stick %.2f %.2f, jump %d, crouch %d%s\n",
				s_iFrames, bWorld ? "level" : "no level", s_rgHand[ 0 ].valid ? "L" : "-", s_rgHand[ 1 ].valid ? "R" : "-",
				s_bCursorMode ? "pointer" : "game", s_bPointerOnScreen ? " on screen" : "", s_flTurnYaw, s_rgHand[ 1 ].state.rAxis[ 0 ].x,
				s_rgHand[ 1 ].state.rAxis[ 0 ].y, s_rgButtonDown[ RCVB_JUMP ] ? 1 : 0, s_rgButtonDown[ RCVB_DUCK ] ? 1 : 0, s_bPhysCrouch ? " (for real)" : "" );
			s_iFrames = 0;
			s_flNext = now + 1;
		}
	}

	s_bEyesDrawn = false;
	s_bInputThisFrame = false;

	// the next frame's poses (this waits for the headset)
	s_pComp->PostPresentHandoff();
	s_bPoses = s_pComp->WaitGetPoses( s_rgPoses, vr::k_unMaxTrackedDeviceCount, NULL, 0 ) == vr::VRCompositorError_None;

	// a headset game cannot wait 20 ms a frame because the desktop window lost the focus (hw.dll CEngine::Frame)
	static float s_flLastFocus;
	if ( s_hWnd && GetForegroundWindow() != s_hWnd )
	{
		float t = gEngfuncs.GetClientTime();
		if ( t - s_flLastFocus > 2 || t < s_flLastFocus )
		{
			s_flLastFocus = t;
			keybd_event( VK_MENU, 0, 0, 0 );
			keybd_event( VK_MENU, 0, KEYEVENTF_KEYUP, 0 );
			SetForegroundWindow( s_hWnd );
		}
	}
}
