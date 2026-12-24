// ReCoF VR (rc_vr.cpp): Cry of Fear in a headset through OpenVR (SteamVR), only with the -vr launch option.
//
// Without -vr nothing here runs and openvr_api.dll is never loaded, so flat play is unchanged. With it, the engine's
// own pass loop (hw.dll V_RenderView repeats V_CalcRefdef and R_RenderView while ref_params.nextView is set, the
// loop Cry of Fear's head shield already uses) draws each eye into its own framebuffer; opengl32.dll (the wrapper)
// gives each eye the headset's projection and viewport; at the buffer swap the HUD and the menus go on a screen in
// front of the player, both eyes go to the compositor and the left eye goes to the desktop window.

#ifndef RC_VR_H
#define RC_VR_H

struct ref_params_s;
struct usercmd_s;
struct cl_entity_s;

// at client start (rc_client.cpp): -vr or -openvr starts OpenVR; false if not asked for or if it failed
bool	RcVR_Init( void );

// OpenVR is running: the VR paths are on
bool	RcVR_Active( void );
#define RCVR_HINTS "resource/vr_hints.txt"	// B643

// the second eye's passes draw what the first eye drew: once-a-frame work is skipped (RcSmooth_RenderOnly)
bool	RcVR_SecondEye( void );

// view.cpp V_CalcRefdef in VR: the four passes (left eye, its head shield, right eye, its head shield); pfnGame
// computes the game's view once a frame (V_CalcNormalRefdef and the rest), bOwnView says whether it is the
// player's own first person view; pfnPassEnd ends each pass (the render origin, the client renderer's setup)
void	RcVR_CalcRefdef( struct ref_params_s *pparams, void ( *pfnGame )( struct ref_params_s * ), int ( *pfnOwnView )( struct ref_params_s * ),
	void ( *pfnPassEnd )( struct ref_params_s * ) );

// B629: while an eye is being drawn, its size; false outside the eyes (flat play, the window)
bool	RcVR_EyeSize( int &w, int &h );

// B629: round a glCopyTex(Sub)Image2D of the picture drawn so far: a multisampled eye cannot be copied from, so it is
// resolved first and read from there. Nothing outside the eyes
void	RcVR_EyeCopy( bool bStart );

// B629: the smallest texture that holds an eye's picture (the water's screen textures); 0 without VR
void	RcVR_EyeTexSize( int &w, int &h );

// hud_redraw.cpp, first thing in HUD_Redraw: the eyes are drawn, the 2D goes to the window
void	RcVR_HudRedrawStart( void );

// input.cpp CL_CreateMove, at the end: the controllers' movement, buttons and aim
void	RcVR_CreateMove( float frametime, struct usercmd_s *cmd, int active, int bAim );

// hud_update.cpp: the field of view the engine culls with
float	RcVR_CullFov( void );

// gl_renderer.cpp PrepareRenderer: the client renderer's frustum (viewsize argument)
float	RcVR_CullViewsize( void );

// entity.cpp HUD_CreateEntities: the two hands, and what they hold this frame (rc_vrhands.h)
void	RcVR_CreateEntities( void );

// ev_common.cpp EV_GetGunPosition: the gun's offset from the eye this frame, when the shots leave from the hand
bool	RcVR_HandOffset( float *off );

// gl_studiomodel.cpp lighting: the scale the hand model's bone matrices got (RcVR_AdjustBones), 1 for others
float	RcVR_BoneScale( struct cl_entity_s *ent );

// B636, gl_studiomodel.cpp: which meshes of a model are drawn: a weapon without its hands, the hands alone, or all
enum { RCVR_MESH_ALL, RCVR_MESH_WEAPON, RCVR_MESH_HANDS, RCVR_MESH_NONE };
int		RcVR_Meshes( struct cl_entity_s *ent );
bool	RcVR_SkipMesh( int iMeshes, void *pStudioHeader, const void *pSubModel, const void *pMesh, const char *texture );
// one of the two hands' own models
bool	RcVR_IsHand( struct cl_entity_s *ent );

// B636, GameStudioModelRenderer.cpp: before a model is drawn, the depth range of the weapon model
// after: once it is drawn
void	RcVR_ModelDepth( struct cl_entity_s *ent, bool bAfter = false );
// the left hand's flashlight, lantern or second weapon (head shield type 3) is drawn after the weapon model
bool	RcVR_LeftItem( void );

// GameStudioModelRenderer.cpp: a model drawn without its events (the second eye, the hands)
bool	RcVR_NoEvents( struct cl_entity_s *ent );
// B641, entity.cpp: the pump's and the bolt's sounds in a shot's animation, when the hand works them
bool	RcVR_NoGunSound( const struct cl_entity_s *ent, const char *psz );

// StudioModelRenderer.cpp, after a model's bones are set up: the hands and what they hold go to the controllers
void	RcVR_AdjustBones( struct cl_entity_s *ent, void *pStudioHeader, float ( *bonetransform )[ 128 ][ 3 ][ 4 ], float ( *lighttransform )[ 128 ][ 3 ][ 4 ] );

// tri.cpp: the pass that only gives the window back for the game menu's drawing (B633): nothing is drawn in it
bool	RcVR_NullPass( void );

// B637, the controllers' buttons (rc_vr_bind_*): a control's action by number, the ids (NULL past the last one), the
// actions' titles, a new action for a control (no control: all of them; no action: its default), and for the game's
// hints the control of a command, NULL without VR or when none has it
int		RcVR_Bind( int c );
const char *RcVR_ControlId( int c );
const char *RcVR_ActionId( int b );
const char *RcVR_ActionTitle( int b );
void	RcVR_SetBind( const char *pszControl, const char *pszAction );
const char *RcVR_KeyName( const char *pszCommand );

// a short buzz of the right controller, in microseconds (at most 3999): the pointer over a button (B633)
void	RcVR_Pulse( int us );

// rc_vrmenu.cpp (B633): the main menu's place in a headset
bool	RcVrMenu_On( void );			// VR, and rc_vr_menu is not 0
bool	RcVrMenu_Level( void );			// the VR menu's map is loaded
const char *RcVrMenu_Map( void );		// the main menu's map: the VR one (made if needed), or c_game_menu1
void	RcVrMenu_Load( bool bLeave );	// loads it; bLeave disconnects first
void	RcVrMenu_Frame( void );			// HUD_Frame

// rc_rml.cpp (B633): the VR menu's page
void	RcRml_VrMenuGame( void );		// Y in a level: the page over the paused game, or closed
bool	RcRml_VrBack( void );			// B or Y with a page open: a step back; false when no page took it
bool	RcRml_VrVisible( void );		// the page shows

#endif // RC_VR_H
