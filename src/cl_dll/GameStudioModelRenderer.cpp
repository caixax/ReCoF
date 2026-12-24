//========= Copyright © 1996-2002, Valve LLC, All rights reserved. ============
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================

#include <assert.h>
#include "hud.h"
#include "cl_util.h"
#include "const.h"
#include "com_model.h"
#include "studio.h"
#include "entity_state.h"
#include "cl_entity.h"
#include "dlight.h"
#include "triangleapi.h"

#include <stdio.h>
#include <string.h>
#include <memory.h>
#include <math.h>

#include "studio_util.h"
#include "r_studioint.h"

#include "StudioModelRenderer.h"
#include "GameStudioModelRenderer.h"

#include "gl_renderer.h"
#include "rc_prof.h"	// ReCoF
#include "rc_bones.h"	// ReCoF (B339)
#include "rc_client.h"	// ReCoF
#include "rc_vr.h"	// ReCoF VR

//
// Override the StudioModelRender virtual member functions here to implement custom bone
// setup, blending, etc.
//

// Global engine <-> studio model rendering code interface
extern engine_studio_api_t IEngineStudio;

// The renderer object, created on the stack.
CGameStudioModelRenderer g_StudioRenderer;
/*
====================
CGameStudioModelRenderer

====================
*/
CGameStudioModelRenderer::CGameStudioModelRenderer( void )
{
}

////////////////////////////////////
// Hooks to class implementation
////////////////////////////////////

/*
====================
R_StudioDrawPlayer

====================
*/
int R_StudioDrawPlayer( int flags, entity_state_t *pplayer )
{
	RcProfScope prof( RCP_MODELS );	// ReCoF
	RcBones_Launch();	// ReCoF (B339): the bones of the frame's models on the workers, before the first one
	RcProf_Count( RCC_MODELS );

	RendererDrawNormal(); // buz: make shure that world draws before any studiomodel
	return g_StudioRenderer.StudioDrawPlayer( flags, pplayer );
}

/*
====================
R_StudioDrawModel

====================
*/
int R_StudioDrawModel( int flags )
{
	RcProfScope prof( RCP_MODELS );	// ReCoF
	RcBones_Launch();	// ReCoF (B339): the bones of the frame's models on the workers, before the first one
	RcProf_Count( RCC_MODELS );
	if ( IEngineStudio.GetCurrentEntity() && IEngineStudio.GetCurrentEntity()->curstate.movetype == MOVETYPE_STEP )
		RcProf_Count( RCC_MONSTERS );	// ReCoF (B337)

	// ReCoF VR: the second eye draws what the first eye drew, its events (sounds, muzzle flashes, shells) fired
	// there; the left hand is a copy of the weapon model, whose events are the weapon's
	if ( RcVR_NoEvents( IEngineStudio.GetCurrentEntity() ) )
		flags &= ~STUDIO_EVENTS;

	if (IEngineStudio.GetCurrentEntity() != IEngineStudio.GetViewEntity() && IEngineStudio.GetCurrentEntity()->curstate.renderfx != 161)
		RendererDrawNormal(); // buz: make shure that world draws before any studiomodel

	// ReCoF: rc_viewmodel_fov
	if ( IEngineStudio.GetCurrentEntity() == IEngineStudio.GetViewEntity() )
	{
		if ( flags & STUDIO_RENDER )
			RcVR_ModelDepth( IEngineStudio.GetViewEntity() );	// ReCoF VR (B636)
		int iFov = RcViewmodelFovBegin();
		int iResult = g_StudioRenderer.StudioDrawModel( flags );
		RcViewmodelFovEnd( iFov );
		if ( ( flags & STUDIO_RENDER ) && RcVR_LeftItem() )
			g_StudioRenderer.StudioDrawHeadShield();	// ReCoF VR (B636): the left hand's, not in a pass over everything
		return iResult;
	}
	if ( !( flags & STUDIO_RENDER ) )
		return g_StudioRenderer.StudioDrawModel( flags );

	cl_entity_t *pRcEnt = IEngineStudio.GetCurrentEntity();
	RcVR_ModelDepth( pRcEnt );	// ReCoF VR (B636)
	int iRcResult = g_StudioRenderer.StudioDrawModel( flags );
	RcVR_ModelDepth( pRcEnt, true );
	return iRcResult;
}

/*
====================
R_StudioInit

====================
*/
void R_StudioInit( void )
{
	g_StudioRenderer.Init();
}

// The simple drawing interface we'll pass back to the engine
r_studio_interface_t studio =
{
	STUDIO_INTERFACE_VERSION,
	R_StudioDrawModel,
	R_StudioDrawPlayer,
};

/*
====================
HUD_GetStudioModelInterface

Export this function for the engine to use the studio renderer class to render objects.
====================
*/
// ReCoF (B337): rc_prof times the engine's studio lighting, which every model drawn calls, through wrappers in
// IEngineStudio that pass each call on unchanged
static void ( *s_pfnRcDynamicLight )( struct cl_entity_s *ent, struct alight_s *plight );
static void ( *s_pfnRcEntityLight )( struct alight_s *plight );
static void ( *s_pfnRcSetupLighting )( struct alight_s *plighting );

static void RcProfDynamicLight( struct cl_entity_s *ent, struct alight_s *plight )
{
	RcProfScope prof( RCP_MDL_SLIGHT );
	s_pfnRcDynamicLight( ent, plight );
}

static void RcProfEntityLight( struct alight_s *plight )
{
	RcProfScope prof( RCP_MDL_SLIGHT );
	s_pfnRcEntityLight( plight );
}

static void RcProfSetupLighting( struct alight_s *plighting )
{
	RcProfScope prof( RCP_MDL_SLIGHT );
	s_pfnRcSetupLighting( plighting );
}

void RcProf_HookStudio( void )
{
	s_pfnRcDynamicLight = IEngineStudio.StudioDynamicLight;
	s_pfnRcEntityLight = IEngineStudio.StudioEntityLight;
	s_pfnRcSetupLighting = IEngineStudio.StudioSetupLighting;
	IEngineStudio.StudioDynamicLight = RcProfDynamicLight;
	IEngineStudio.StudioEntityLight = RcProfEntityLight;
	IEngineStudio.StudioSetupLighting = RcProfSetupLighting;
}

#define DLLEXPORT __declspec( dllexport )
extern "C" int DLLEXPORT HUD_GetStudioModelInterface( int version, struct r_studio_interface_s **ppinterface, struct engine_studio_api_s *pstudio )
{
	if ( version != STUDIO_INTERFACE_VERSION )
		return 0;

	// Point the engine to our callbacks
	*ppinterface = &studio;

	// Copy in engine helper functions
	memcpy( &IEngineStudio, pstudio, sizeof( IEngineStudio ) );
	RcProf_HookStudio();	// ReCoF (B337)

	// Initialize local variables, etc.
	R_StudioInit();

	// Success
	return 1;
}

extern int g_iHeadShieldType_guess;

void ExtDrawShield( void ) // buz test
{
	if ( RcVR_LeftItem() )
		return;	// ReCoF VR (B636): drawn after the weapon model
	// ReCoF: rc_viewmodel_fov, also for the left hand item (head shield type 3), which follows the weapon model
	int iFov = g_iHeadShieldType_guess == 3 ? RcViewmodelFovBegin() : 0;
	g_StudioRenderer.StudioDrawHeadShield( );
	RcViewmodelFovEnd( iFov );
}

void DrawCustomEntModel(cl_entity_t *ent, int amb, int shade) // buz
{
	g_StudioRenderer.StudioDrawCustomEntity(ent, amb, shade);
}
