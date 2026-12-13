//actor.c
//This file compiled with physobjet.c

#include <sl_def.h>
#include "def.h"
#include "pcmsys.h"
#include "sound.h"
#include "mymath.h"
#include "render.h"
#include "mloader.h"

#include "collision.h"
#include "particle.h"
#include "input.h"
#include "draw.h"
#include "physobjet.h"

_actor spawned_actors[MAX_PHYS_PROXY];

_lineTable cur_actor_line_table;
_pathStepHost pathStepHeap;

unsigned char * sectorPathHeap;

unsigned char * pathStackPtr;
unsigned char * pathStackMax;

// Design Evaluation:
// The system allocates memory for one path guide per adjacent sector, generally speaking; sometimes two.
// This is a design flaw; using sector barriers for pathing in addition to rendering will cause problems.
// However, this flaw can be mitigated with designer intervention tools of a different kind.
// The level designer must be able to manually designate path nodes.
// What is likely to be easiest and most helpful to design is a material property which
// designates the center of a polygon to be a path node.
// But what will the pathing system do with these manually placed nodes?
// Surely, some of them could represent additional borders between sectors....?
// But more importantly, they need to represent turning points, essentially; places that guide the AI through obstacles.
// Thus, the role of an intrasector path guide is to provide an alternative to normal pathing exception:
// Upon pathing exception LOS check to target failing, check LOS to an intrasector node.
// If there is LOS to this node, navigate to that node instead of the exception path.
// If there is no LOS to this node, increment node counter, and wait until next exception release check to check again.
// Perhaps the system would optimally order the check by the nodes closest to the desired sector border.
// It also needs to flag intrasector nodes it has already visited on this path so it doesn't go back to a used one...?


//Handler function which will populate the goal position and goal floor ID.
void	actorPopulateGoalInfo(_actor * act, int * goal, int target_sector)
{

	act->pathGoal[X] = goal[X];
	act->pathGoal[Y] = goal[Y];
	act->pathGoal[Z] = goal[Z];
	
	act->pathTarget[X] = goal[X];
	act->pathTarget[Y] = goal[Y];
	act->pathTarget[Z] = goal[Z];
	
	act->curPathStep = 0;
	act->pathingLatch = 0;
	act->atGoal = 0;
	
	//Initializer.
	_pathStep * stepList = &pathStepHeap.steps[act->actorID][0];
	stepList[0].pos = act->pathTarget;
	
	act->goalSector = broad_phase_sector_finder(act->pathGoal, levelPos, &sectors[target_sector]);
}


int		actor_per_polygon_collision(_actor * act, _lineTable * realTimeAxis, entity_t * ent, int * ent_pos)
{
	//Plan:
	// 1. Edge wind test the center-face with the plane being tested
	// 2. Project the center-face to the plane being tested
	// 3. Test the projected point to see if it is inside the actor
	// 4. If it is inside the actor, conduct collision response.
	// Actors are thusly allowed to rotate to the direction they are facing.
	// This makes collision testing slightly more expensive, but honestly it makes other code and mechanics better.
	
	//If the entity is not loaded, cease the test.
	if(ent->file_done != true) return 0;
	//If the actor is not within a reasonable radius of the object, cease the test.
	int cDif[3];
	cDif[X] = (JO_ABS(ent_pos[X] - act->pos[X]) - (act->box->radius[X]<<2))>>16;
	cDif[Y] = (JO_ABS(ent_pos[Y] - act->pos[Y]) - (act->box->radius[Y]<<2))>>16;
	cDif[Z] = (JO_ABS(ent_pos[Z] - act->pos[Z]) - (act->box->radius[Z]<<2))>>16;
	if(cDif[X] > ent->radius[X] || cDif[Y] > ent->radius[Y] || cDif[Z] > ent->radius[Z]) return 0;
	

	
	GVPLY * mesh = ent->pol;
	_boundBox * box = act->box;
	static int plane_center[3];
	static int plane_points[4][3];
	static int anchor_to_plane[3];
	static int used_normal[3];
	static int potential_hit[3];
	int surfHit = 0;
	
	//Spend a moment to find the major X and major Z axis
	int * mz;
	int * mx;
	int * px[2];
	int * pz[2];
	
	if(JO_ABS(box->UVX[Z]) >= JO_ABS(box->UVZ[Z]))
	{
		//If UVX has a more major Z than the Z axis, then the X axis can hitherto be used as the Z.
		mz = &box->UVX[0];
		pz[0] = &realTimeAxis->xp0[0];
		pz[1] = &realTimeAxis->xp1[0];

		mx = &box->UVZ[0];
		px[0] = &realTimeAxis->zp0[0];
		px[1] = &realTimeAxis->zp1[0];
	} else {
		//Otherwise, traditional use of each axis applies.
		mx = &box->UVX[0];
		px[0] = &realTimeAxis->xp0[0];
		px[1] = &realTimeAxis->xp1[0];

		mz = &box->UVZ[0];
		pz[0] = &realTimeAxis->zp0[0];
		pz[1] = &realTimeAxis->zp1[0];
	}
	

	for(unsigned int i = 0; i < mesh->nbPolygon; i++)
	{
		
		//////////////////////////////////////////////////////////////
		// Add the position of the mesh to the position of its points
		// PDATA vector space is inverted, so we negate them
		// "Get world-space point position"
		//////////////////////////////////////////////////////////////
		plane_center[X] = 0;
		plane_center[Y] = 0;
		plane_center[Z] = 0;
		for(int u = 0; u < 4; u++)
		{
		plane_points[u][X] = (mesh->pntbl[mesh->pltbl[i].vertices[u]][X] + ent_pos[X] ); 
		plane_points[u][Y] = (mesh->pntbl[mesh->pltbl[i].vertices[u]][Y] + ent_pos[Y] ); 
		plane_points[u][Z] = (mesh->pntbl[mesh->pltbl[i].vertices[u]][Z] + ent_pos[Z] );
		//Add to the plane's center
		plane_center[X] += plane_points[u][X];
		plane_center[Y] += plane_points[u][Y];
		plane_center[Z] += plane_points[u][Z];
		}
		//Divide sum of plane points by 4 to average all the points
		plane_center[X] >>=2;
		plane_center[Y] >>=2;
		plane_center[Z] >>=2;
		
		used_normal[X] = mesh->nmtbl[i][X];
		used_normal[Y] = mesh->nmtbl[i][Y];
		used_normal[Z] = mesh->nmtbl[i][Z];
		
		//Exceptor: if the plane is not single-plane (i.e. must collide on both sides), we need to find which side we're on.
		if(!(mesh->attbl[i].render_data_flags & GV_FLAG_SINGLE))
		{
			anchor_to_plane[X] = (act->pos[X] - plane_center[X])>>16;
			anchor_to_plane[Y] = (act->pos[Y] - plane_center[Y])>>16;
			anchor_to_plane[Z] = (act->pos[Z] - plane_center[Z])>>16;
			
			int anchor_scale = (anchor_to_plane[X] * mesh->nmtbl[i][X]) + (anchor_to_plane[Y] * mesh->nmtbl[i][Y]) + (anchor_to_plane[Z] * mesh->nmtbl[i][Z]);
			
			if(anchor_scale < 0) 
			{
				used_normal[X] = -mesh->nmtbl[i][X];
				used_normal[Y] = -mesh->nmtbl[i][Y];
				used_normal[Z] = -mesh->nmtbl[i][Z];
			}
		}
		
		//Exceptor: if the plane is not physical (no collision), don't try to collide with it.
		if(!(mesh->attbl[i].render_data_flags & GV_FLAG_PHYS)) continue;
		
		switch(mesh->maxtbl[i])
		{
			case(N_Yp):
			//////////////////////////////////////////////////////////////
			// Ceiling branch (treated as wall)
			//////////////////////////////////////////////////////////////
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], realTimeAxis->yp0, mesh->maxtbl[i], 12))
			{
				ray_to_plane(box->UVY, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, act->nextPos, realTimeAxis->yp1, 16384))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
				}
			}
			break;
			case(N_Yn):
			if(act->info.flags.hitFloor) break;
			//////////////////////////////////////////////////////////////
			// Floor branch
			//////////////////////////////////////////////////////////////
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], realTimeAxis->yp0, mesh->maxtbl[i], 12))
			{
				ray_to_plane(box->UVY, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, act->nextPos, realTimeAxis->yp0, 65536))
				{	
					act->floorPos[X] = potential_hit[X];
					act->floorPos[Y] = potential_hit[Y];
					act->floorPos[Z] = potential_hit[Z];
					act->info.flags.hitFloor = 1;
					surfHit = 1;
				}
			}
			break;
			case(N_Xp):
			case(N_Xn):
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], px[1], mesh->maxtbl[i], 12))
			{
				//spr_sprintf(20, 24, "X");
				ray_to_plane(mx, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, px[0], px[1], 65536))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
					
				}
			}
			break;
			case(N_Zp):
			case(N_Zn):
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], pz[1], mesh->maxtbl[i], 12))
			{
				//spr_sprintf(20, 36, "Z");
				ray_to_plane(mz, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, pz[0], pz[1], 65536))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
					
				}
			}
			break;
		}
	
	}
	
	if(surfHit)
	{
		return 1;
	} else {
		return 0;
	}
	
}


int		actor_sector_collision(int actor_id, _lineTable * realTimeAxis, _sector * sct, int * ent_pos)
{
	
	if(!sct->nbPolygon) return 0;
	
	_actor * act = &spawned_actors[actor_id];
	
	entity_t * ent = sct->ent;
	GVPLY * mesh = ent->pol;
	_boundBox * box = act->box;
	static int plane_center[3];
	static int plane_points[4][3];
	static int anchor_to_plane[3];
	static int used_normal[3];
	static int potential_hit[3];
	int surfHit = 0;
	
	//Spend a moment to find the major X and major Z axis
	int * mz;
	int * mx;
	int * px[2];
	int * pz[2];
	
	if(JO_ABS(box->UVX[Z]) >= JO_ABS(box->UVZ[Z]))
	{
		//If UVX has a more major Z than the Z axis, then the X axis can hitherto be used as the Z.
		mz = &box->UVX[0];
		pz[0] = &realTimeAxis->xp0[0];
		pz[1] = &realTimeAxis->xp1[0];

		mx = &box->UVZ[0];
		px[0] = &realTimeAxis->zp0[0];
		px[1] = &realTimeAxis->zp1[0];
	} else {
		//Otherwise, traditional use of each axis applies.
		mx = &box->UVX[0];
		px[0] = &realTimeAxis->xp0[0];
		px[1] = &realTimeAxis->xp1[0];

		mz = &box->UVZ[0];
		pz[0] = &realTimeAxis->zp0[0];
		pz[1] = &realTimeAxis->zp1[0];
	}
	
	for(unsigned int i = 0; i < sct->nbPolygon; i++)
	{
		//Collsion Addendum:
		//With a simplified collision system using unrotating boxes, a collision proxy's center may interact with the wall.
		//In other words, it's possible to use any 90d convex wall edge to jackknife yourself into hammerspace. Not good.
		//The solution is barbaric: make every wall (and... floor, i guess) slightly bigger than it appears.
		//Method: Center the plane points around center, multiply by a fixed amount, add back to plane center, then add world pos.

		int alias = sct->pltbl[i];
		plane_center[X] = 0;
		plane_center[Y] = 0;
		plane_center[Z] = 0;
		for(int u = 0; u < 4; u++)
		{
		plane_points[u][X] = (mesh->pntbl[mesh->pltbl[alias].vertices[u]][X]);
		plane_points[u][Y] = (mesh->pntbl[mesh->pltbl[alias].vertices[u]][Y]); 
		plane_points[u][Z] = (mesh->pntbl[mesh->pltbl[alias].vertices[u]][Z]);
		//Add to the plane's center
		plane_center[X] += plane_points[u][X];
		plane_center[Y] += plane_points[u][Y];
		plane_center[Z] += plane_points[u][Z];
		}
		//Divide sum of plane points by 4 to average all the points
		plane_center[X] >>=2;
		plane_center[Y] >>=2;
		plane_center[Z] >>=2;
		for(int u = 0; u < 4; u++)
		{
			plane_points[u][X] -= plane_center[X];
			plane_points[u][Y] -= plane_center[Y];
			plane_points[u][Z] -= plane_center[Z];
			plane_points[u][X] = fxm(plane_points[u][X], 72089); //(1.1)
			plane_points[u][Y] = fxm(plane_points[u][Y], 72089);
			plane_points[u][Z] = fxm(plane_points[u][Z], 72089);
			plane_points[u][X] += plane_center[X] + ent_pos[X];
			plane_points[u][Y] += plane_center[Y] + ent_pos[Y];
			plane_points[u][Z] += plane_center[Z] + ent_pos[Z];
		}
		
		//Now for the world-space plane center calculation
		plane_center[X] = 0;
		plane_center[Y] = 0;
		plane_center[Z] = 0;
		
		for(int u = 0; u < 4; u++)
		{
		plane_center[X] += plane_points[u][X];
		plane_center[Y] += plane_points[u][Y];
		plane_center[Z] += plane_points[u][Z];
		}
		//Divide sum of plane points by 4 to average all the points
		plane_center[X] >>=2;
		plane_center[Y] >>=2;
		plane_center[Z] >>=2;
		
		
		used_normal[X] = mesh->nmtbl[alias][X];
		used_normal[Y] = mesh->nmtbl[alias][Y];
		used_normal[Z] = mesh->nmtbl[alias][Z];

		
		//Exceptor: if the plane is not single-plane (i.e. must collide on both sides), we need to find which side we're on.
		if(!(mesh->attbl[alias].render_data_flags & GV_FLAG_SINGLE))
		{
			
			anchor_to_plane[X] = (act->pos[X] - plane_center[X])>>16;
			anchor_to_plane[Y] = (act->pos[Y] - plane_center[Y])>>16;
			anchor_to_plane[Z] = (act->pos[Z] - plane_center[Z])>>16;
			int anchor_scale = (anchor_to_plane[X] * used_normal[X]) + (anchor_to_plane[Y] * used_normal[Y]) + (anchor_to_plane[Z] * used_normal[Z]);
			
			if(anchor_scale < 0) 
			{
				used_normal[X] = -mesh->nmtbl[alias][X];
				used_normal[Y] = -mesh->nmtbl[alias][Y];
				used_normal[Z] = -mesh->nmtbl[alias][Z];
			}
		}
		

		
		//Exceptor: if the plane is not physical (no collision), don't try to collide with it.
		if(!(mesh->attbl[alias].render_data_flags & GV_FLAG_PHYS)) continue;
		
		switch(mesh->maxtbl[alias])
		{
			case(N_Yp):
			//////////////////////////////////////////////////////////////
			// Ceiling branch (treated as wall)
			//////////////////////////////////////////////////////////////
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], realTimeAxis->yp1, mesh->maxtbl[alias], 12))
			{
				ray_to_plane(box->UVY, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, realTimeAxis->yp0, realTimeAxis->yp1, 65536))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
				}
			}
			break;
			case(N_Yn):
			if(act->info.flags.hitFloor) break;
			//////////////////////////////////////////////////////////////
			// Floor branch
			//////////////////////////////////////////////////////////////
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], realTimeAxis->yp0, mesh->maxtbl[alias], 12))
			{
				ray_to_plane(box->UVY, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, realTimeAxis->yp0, realTimeAxis->yp1, 16384))
				{	
					act->floorPos[X] = potential_hit[X];
					act->floorPos[Y] = potential_hit[Y];
					act->floorPos[Z] = potential_hit[Z];
					act->info.flags.hitFloor = 1;
					surfHit = 1;
					act->box->surfID = INVALID_SECTOR;
				}
			}
			break;
			case(N_Xp):
			case(N_Xn):
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], px[1], mesh->maxtbl[alias], 12))
			{
				ray_to_plane(mx, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, px[0], px[1], 16384))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
					if(!act->atGoal && act->goalSector != act->curSector)
					{
						findPathTo(act->goalSector, actor_id);
					}
				}
			}
			break;
			case(N_Zp):
			case(N_Zn):
			if(edge_wind_test(plane_points[0], plane_points[1], plane_points[2], plane_points[3], pz[1], mesh->maxtbl[alias], 12))
			{
				ray_to_plane(mz, act->nextPos, used_normal, plane_center, potential_hit);
				if(isPointonSegment(potential_hit, pz[0], pz[1], 16384))
				{
					act->wallPos[X] = potential_hit[X];
					act->wallPos[Y] = potential_hit[Y];
					act->wallPos[Z] = potential_hit[Z];
					actor_hit_wall(act, used_normal);
					if(!act->atGoal && act->goalSector != act->curSector)
					{
						findPathTo(act->goalSector, actor_id);
					}
				}
			}
			break;
		}


	
	}
	
	if(surfHit)
	{
		return 1;
	} else {
		return 0;
	}
}


Bool	actor_collide_boxes(_actor * act, _boundBox * stator, _boundBox * mover, _lineTable * moverTimeAxis, short obj_type_data)
{

static FIXED bigRadius = 0;

static POINT centerDif = {0, 0, 0};

static POINT lineEnds[9];

static Bool lineChecks[9];
		
static FIXED bigDif = 0;


//Box Populated Check
if(stator->status[1] != 'C')
{
	return false;
}


//Box Distance Culling Check
bigRadius = JO_MAX(JO_MAX(JO_MAX(JO_MAX(JO_ABS(stator->Xplus[X]), JO_ABS(stator->Xplus[Y])), JO_ABS(stator->Xplus[Z])),
		JO_MAX(JO_MAX(JO_ABS(stator->Yplus[X]), JO_ABS(stator->Yplus[Y])), JO_ABS(stator->Yplus[Z]))),
		JO_MAX(JO_MAX(JO_ABS(stator->Zplus[X]), JO_ABS(stator->Zplus[Y])), JO_ABS(stator->Zplus[Z])));
		

centerDif[X] = stator->pos[X] - mover->pos[X];
centerDif[Y] = stator->pos[Y] - mover->pos[Y];
centerDif[Z] = stator->pos[Z] - mover->pos[Z];


bigDif = JO_MAX(JO_MAX(JO_ABS(centerDif[X]), JO_ABS(centerDif[Y])),JO_ABS(centerDif[Z]));
if(bigDif > (bigRadius<<1)) return false;

//If the collision proxy is not ready for this frame, make it.
if(stator->status[3] != 'B')
{
	finalize_collision_proxy(stator);
}

	for(int i = 0; i < 6; i++)
	{
   		//Backfacing Faces
		if(fxdot(centerDif, stator->nmtbl[i]) > 0) continue;
		//Drawing lines to face
		
		lineChecks[X] = line_hit_plane_here(moverTimeAxis->xp0, moverTimeAxis->xp1, stator->cftbl[i],
										stator->nmtbl[i], stator->pos, 16384, lineEnds[X]);
		lineChecks[Y] = line_hit_plane_here(moverTimeAxis->yp0, moverTimeAxis->yp1, stator->cftbl[i],
										stator->nmtbl[i], stator->pos, 65536, lineEnds[Y]);
		lineChecks[Z] = line_hit_plane_here(moverTimeAxis->zp0, moverTimeAxis->zp1, stator->cftbl[i],
										stator->nmtbl[i], stator->pos, 16384, lineEnds[Z]);
		for(int u = 0; u < 3; u++)
		{
			if(lineChecks[u])
			{
				if(edge_wind_test(stator->pltbl[i][0], stator->pltbl[i][1], stator->pltbl[i][2], stator->pltbl[i][3], lineEnds[u], stator->maxtbl[i], 12))
				{
					mover->collisionID = stator->boxID;
					stator->collisionID = mover->boxID;
					centerDif[X] = stator->nmtbl[i][X];
					centerDif[Y] = stator->nmtbl[i][Y];
					centerDif[Z] = stator->nmtbl[i][Z];
					actor_hit_wall(act, centerDif);
					
					if(stator->status[6] != 0)
					{
						//Collision belongs to an actor.
						//The actor should collide.
						_actor * act2 = &spawned_actors[(int)stator->status[6]];
						centerDif[X] = -stator->nmtbl[i][X];
						centerDif[Y] = -stator->nmtbl[i][Y];
						centerDif[Z] = -stator->nmtbl[i][Z];
						actor_hit_wall(act2, centerDif);
					}
					return true;
				} 
			}
		}  
	}

	return false;
}


int create_actor_from_spawner(_declaredObject * spawner, int boxID)
{
	//First, check the spawner to make sure it's actually a spawner.
	unsigned short * edata = &spawner->type.ext_dat;
	int actor_number = -1;
	
	if(GET_ETYPE(*edata) != SPAWNER) return actor_number;
	if(*edata & SPAWNER_ACTIVE) return actor_number;
	if(*edata & SPAWNER_DISABLED) return actor_number;
	//Next, check the active actor list to see if there are any open slots.
	for(int i = 0; i < MAX_PHYS_PROXY; i++)
	{
		if(spawned_actors[i].info.flags.active)
		{
			continue;
		} else {
			actor_number = i;
		}
	}
	//In the case where no open slot was found, the actor number will be -1. Exit the function.
	spawner->more_data = MAX_PHYS_PROXY;
	if(actor_number == -1) return actor_number;
	//Otherwise, we will continue setting up the new actor.
	_actor * act = &spawned_actors[actor_number];
	//Report back the actor entry number to the spawner.
	spawner->more_data = actor_number;
	act->pos[X] = spawner->pos[X];
	act->pos[Y] = spawner->pos[Y];
	act->pos[Z] = spawner->pos[Z];
	act->nextPos[X] = spawner->pos[X];
	act->nextPos[Y] = spawner->pos[Y];
	act->nextPos[Z] = spawner->pos[Z];
	act->dV[X] = 0;
	act->dV[Y] = 0;
	act->dV[Z] = 0;
	act->velocity[X] = 0;
	act->velocity[Y] = 0;
	act->velocity[Z] = 0;
	act->dirUV[X] = 0;
	act->dirUV[Y] = -(1<<16);
	act->dirUV[Z] = 0;
	act->lifetime = 0;
	act->floorPos[X] = 0;
	act->floorPos[Y] = 0;
	act->floorPos[Z] = 0;
	act->wallPos[X] = 0;
	act->wallPos[Y] = 0;
	act->wallPos[Z] = 0;
	act->pathingFrom[X] = 0;
	act->pathingFrom[Y] = 0;
	act->pathingFrom[Z] = 0;
	act->rot[X] = 0;
	act->rot[Y] = spawner->rot[Y];
	act->rot[Z] = 0;
	act->dRot[X] = 0;
	act->dRot[Y] = 0;
	act->dRot[Z] = 0;
	act->totalFriction = 0;
	act->pathingLatch = 1;
	act->exceptionTimer = 0;
	act->spawnTimer = 0;
	act->movespeed = 32768;
	act->movespeed_modifier = 0;
	act->curSector = spawner->curSector;
	act->curPathStep = INVALID_SECTOR;
	act->exceptionStep = INVALID_SECTOR;
	
	act->pathGoal[X] = 0;
	act->pathGoal[Y] = 0;
	act->pathGoal[Z] = 0;
	act->atGoal = 1;
	act->aggroTimer = 0;
	act->nolosTimer = 0;
	act->goalSector = INVALID_SECTOR;
	act->attackedThisAnim = 0;
	
	act->attackTime1 = 5<<16;
	act->attackTime2 = 1<<16;
	act->attackTimer = 0;
	
	act->spawner = spawner;
	act->entity_ID = spawner->type.entity_ID;
	act->info.flags.active = 1;
	act->info.flags.alive = 1;
	act->info.flags.hitWall = 0;
	act->info.flags.hitFloor = 0;
	act->info.flags.animationLock = 0;
	act->info.flags.inCombat = 0;
	act->type = GET_SPAWNED_TYPE(*edata);
	act->boxID = boxID;
	
	act->spawner->type.ext_dat |= SPAWNER_ACTIVE;
	
	switch(act->type)
	{
		case(SPAWNER_T_EXAMPLE):
		act->maxHealth = 1;
		act->health = 1;
		break;
		default:
		break;
	}
	return actor_number;
}

void	actor_per_object_processing(_actor * act)
{
	//Horrid solution, but this is what we will do for now.
	//(ideally would create a linked list of all objects in sector to search though instead of just dummy look all objects)
	int position_difference[3];
	
	int printIdx = 0;
	
	for(unsigned int i = 0; i < objNEW; i++)
	{
		_declaredObject * obj = &dWorldObjects[i];
		if(obj->curSector != act->curSector) continue;
		
		if((obj->type.ext_dat & ETYPE) == LDATA)
		{
		//Most objects between actor<->object should be some kind of collision.
		//There are likely going to be gamestate managers that relate to actors, those may be here too.
		position_difference[X] = JO_ABS(act->pos[X] - obj->pos[X]) - act->box->radius[X];
		position_difference[Y] = JO_ABS(act->pos[Y] - obj->pos[Y]) - act->box->radius[Y];
		position_difference[Z] = JO_ABS(act->pos[Z] - obj->pos[Z]) - act->box->radius[Z];

		
		int ldata_type = obj->type.ext_dat & LDATA_TYPE;
		
		switch(ldata_type)
		{
		case(MOVER_TARGET):
		
		
			// spr_sprintf_decimal(8 + (printIdx * (10 * 8)), 50, position_difference[X]);                     
			// spr_sprintf_decimal(8 + (printIdx * (10 * 8)), 62, position_difference[Y]);                       
			// spr_sprintf_decimal(8 + (printIdx * (10 * 8)), 74, position_difference[Z]);
		
			if(position_difference[X] < (obj->type.radius[X]<<16)
			&& position_difference[Y] < (obj->type.radius[Y]<<16)
			&& position_difference[Z] < (obj->type.radius[Z]<<16)
			//Enabling Booleans
			&& (!(obj->type.ext_dat & OBJPOP)))
			{
				if(((obj->type.ext_dat & MOVER_TARGET_TYPE) != MOVER_TARGET_REMOTE)
				&& ((obj->type.ext_dat & MOVER_TARGET_TYPE) != MOVER_TARGET_CALLBACK))
				{
				spr_sprintf(8 + (printIdx * (10 * 8)), 38, "obj(%i)", i);
					
				unsigned int moverTriggerLink = (obj->more_data & 0xFF00)>>8;
				_declaredObject * dwa = &dWorldObjects[moverTriggerLink];
			
				//In such case where an actor has contacted a mover trigger and it is not a remote trigger,
				//the mover should be triggered.
				dwa->type.ext_dat |= OBJPOP;
				dwa->type.effectTimeCount = 0;
				obj->type.effectTimeCount = 0;
				} else {
				//If we are in the radius but the door/mover is triggerable by a button instead,
				//we have an opportunity to trigger a pathing exception towards the button.
				//The first thing we need to do is check if the actor is colliding with the door (e.g. trying to open it).
				//If it is, we can generate a pathing exception.
				
				}
			}
		break;
		default:
		
		break;
		}
	
		}
		printIdx++;
	}
	
}

void	actor_set_animation_state(_actor * act, int animation_number)
{
	int written_value = 1<<animation_number;
	int reg = act->animPriorityQueue;
	int low_bit_counts = 0;
	if(reg != 0)
	{
		while((reg & 1) == 0)
		{
			low_bit_counts++;
			reg>>=1;
		}
	}
	
	if(low_bit_counts > animation_number)
	{
		act->animationTimer = -1;
	}
	
	act->animPriorityQueue |= written_value;
	act->animState |= written_value;
}

void *	adjudicate_actor_animation_queue(_actor * act)
{
	
	// static int ramr = 0;
	// int offs = 0;
	// if(ramr == 0) ramr = act->box->boxID;
	// if(ramr != act->box->boxID) offs += 4;
	// nbg_sprintf(5, 9 + offs, "anim(%i)", act->animPriorityQueue);
	// nbg_sprintf(15, 9 + offs, "stat(%i)", act->animState);
	// nbg_sprintf(5, 10 + offs, "tim(%i)", act->animationTimer);
	
	int shift_count = 0;
	int state_count = 0;
	int reg = act->animPriorityQueue;
	int state = act->animState;
	//In the act of counting out the animation priority queue, we want to clear the animations set on the actor.
	act->animPriorityQueue = 0;
	act->animState = 0;
	animationControl * used_anim = &vw_idle_anim;

	if(entities[act->entity_ID].type != MODEL_TYPE_ANIMATED) return (void*)NULL;

	if(reg == 0 && state == 0) return (void*)used_anim;
	
	if(reg != 0)
	{
		while((reg & 1) == 0)
		{
			shift_count++;
			reg>>=1;
		}
	}
	if(state != 0)
	{
		while((state & 1) == 0)
		{
			state_count++;
			state>>=1;
		}
	}

	switch(shift_count)
	{
	case(SHIFT_ANIM_DEAD)://(highest priority)
	used_anim =	&vw_dead_anim; 
	break;
	case(SHIFT_POSE_DEAD):
	used_anim = &vw_dead_pose;
	break;
	case(SHIFT_ANIM_MELEE):
	used_anim =	&vw_melee_anim;
	break;
	case(SHIFT_ANIM_SHOOT):
	used_anim =	&vw_shoot_anim;
	break;
	case(SHIFT_ANIM_MOVE):
	used_anim =	&vw_move_anim;
	break;
	case(SHIFT_ANIM_AGGRO):
	used_anim =	&vw_aggro_anim;
	break;
	case(SHIFT_ANIM_SPOT):
	used_anim =	&vw_point_anim;
	break;
	case(SHIFT_POSE_SPOT):
	used_anim =	&vw_point_pose;
	break;
	case(SHIFT_ANIM_IDLE):
	used_anim =	&vw_look_anim;
	break;
	default:
	break;
	}
	
	act->animationTimer -= (act->animationTimer > 0) ? delta_time : 0;
	
	if(used_anim->reset_enable == 'Y' && act->animationTimer <= (delta_time<<1) && act->animationTimer > 0)
	{
		switch(shift_count)
		{
		case(SHIFT_POSE_DEAD):
		//used_anim = &vw_dead_pose;//(highest priority)
		break;
		case(SHIFT_ANIM_DEAD):
		//used_anim =	&vw_dead_anim; 
		break;
		case(SHIFT_ANIM_MELEE):
		//used_anim =	&vw_melee_anim;
		act->info.flags.animationLock = 0;
		break;
		case(SHIFT_ANIM_SHOOT):
		act->info.flags.animationLock = 0;
		break;
		case(SHIFT_ANIM_MOVE):
		//used_anim =	&vw_move_anim;
		break;
		case(SHIFT_ANIM_AGGRO):
		//used_anim =	&vw_aggro_anim;
		break;
		case(SHIFT_ANIM_SPOT):
		//used_anim =	&vw_point_anim;
		act->info.flags.locked = 1;
		break;
		case(SHIFT_POSE_SPOT):
		//used_anim =	&vw_point_pose;
		break;
		case(SHIFT_ANIM_IDLE):
		//used_anim =	&vw_look_anim;
		break;
		default:
		break;
		}
	}
	//If animation reset is enabled, we will treat this animation as one that must be played through.
	//When starting an animation we need to set the animation timer of the actor to the length of this animation, and then set the flag back.
	//However, we may have set this animation state from this procedure of animation maintenance.
	//We only want to start this course if we have started the animation state on this frame. If we have not, we don't want to start the animation.
	if(used_anim->reset_enable == 'Y' && act->animationTimer <= 0 && state_count == shift_count)
	{

		act->animPriorityQueue |= (1<<shift_count);
		act->animationTimer = used_anim->time;

	} else if(act->animationTimer > 0)
	{
	//In such case where the used animation had reset enabled but the timer is above zero, we only want to set it back for the next frame.
		act->animPriorityQueue |= (1<<shift_count);
	
		//In the next evaluation, we want to fire the projectile (or melee attack) at the appropriate point during an animation.
		//This is linked to which animation is playing, not the explicit logical state of an actor.
		//Hopefully this works to ensure that attacks occur based on what the actor is visually doing.
		switch(shift_count)
		{
			case(SHIFT_ANIM_SHOOT):
			if(act->animationTimer < ((used_anim->time)>>1) && act->attackedThisAnim == 0)
			{
				int mark[3] = {0,0,0};
				mark[X] = fxm((act->pathUV[X]), 16<<16);
				mark[Y] = fxm((act->pathUV[Y]), 16<<16);
				mark[Z] = fxm((act->pathUV[Z]), 16<<16);
				mark[X] += act->velocity[X];
				mark[Y] += act->velocity[Y];
				mark[Z] += act->velocity[Z];
				spawn_particle(&TestSpr, PROJ_TEST, act->pos, mark, act->curSector, act->boxID);
				act->attackedThisAnim = 1;
			}
			break;
			default:
			break;
		}
	
	}
	

	
	return (void*)used_anim;
	
}

void	actor_threat_evaluation(_actor * act)
{
	//Procedurally speaking, this would ordinarily contain information about how each actor type responds to things that they (are allowed to) see.
	//In this test case, it is always assumed to be evaluating the player.
	if(act->aggroTimer > 0)
	{
		act->info.flags.inCombat = 1;
		act->markedSector = INVALID_SECTOR;
		return;
	}
	
	if(act->distanceToAggroTarget < (512<<16))
	{
		act->info.flags.inCombat = 1;
	}
}

void	actor_attack_evaluation(_actor * act)
{
	//In this function, the actor will evaluate its target
	//(conveniently assumed to be the player)
	//and determine whether it should or can attack.
	//Ranged attacks will have at their basic level a cone-of-fire,
	//so actors will generally decide whether they should get closer before attacking, or not.
	
	//Rather than performing a full evaluation, we'll just put this on a timer rn.
	if(act->attackTimer >= act->attackTime1 && act->distanceToAggroTarget > (64<<16))
	{
		//We need to latch the state such that the actor will stop pathing. Well, in most cases they will stop moving altogether, but I won't leave out that some attacks will move.
		//To do this, rather than override any pathing logic, we will just slow the actor down to 0 with this flag. That way, they will still turn and face the player while this happens.
		act->info.flags.animationLock = 1;
		actor_set_animation_state(act, SHIFT_ANIM_SHOOT);
		
		act->attackTimer = 0;
		act->attackedThisAnim = 0;
	} else if(act->attackTimer >= act->attackTime2 && act->distanceToAggroTarget <= (128<<16))
	{
		//act->info.flags.animationLock = 1;
		actor_set_animation_state(act, SHIFT_ANIM_MELEE);
		
		act->attackTimer = 0;
		act->attackedThisAnim = 0;
	}
	if(!act->info.flags.animationLock) act->attackTimer += delta_time;
	


}


void	actor_idle_actions(int actor_id)
{
	_actor * act = &spawned_actors[actor_id];
	//Goal:
	//To manage the idle state of various actor types.
	//Primarily, this will make the actor look for the player both actively and passively.
	static int intersection_pt[3] = {0,0,0};
	static int hit_id = 0;
	int los_blocked = 0;
	//*we're going to use the player's sector, as that what we are judging LOS to/from here
	_sector * sct = &sectors[you.curSector];
	
	//we need to get a vector from actor->player
	int vec_dif[3] = {-(act->pos[X] + you.pos[X]), -(act->pos[Y] + you.pos[Y]), -(act->pos[Z] + you.pos[Z])};
	int vec_norm[3] = {0,0,0};
	
	quick_normalize(vec_dif, vec_norm);
	
	//Must re-set this variable in order for the hitscan function to be able to properly filter the nearest hit
	intersection_pt[X] = 32766<<16;
	intersection_pt[Y] = 32766<<16;
	intersection_pt[Z] = 32766<<16;
	for(int s = 0; s < (sct->nbVisible+1); s++)
	{
		hitscan_vector_from_position_building(vec_norm, act->pos, &intersection_pt[0], &hit_id, sct->ent, levelPos, &sectors[sct->pvs[s]]);
	}
	//(We also need to do line of sight calculations with movers)
	los_blocked = isPointonSegment(intersection_pt, you.wpos, act->pos, 128);
	
	//nbg_sprintf(5, 7, "los(%i)", los_blocked);
	
	short sprSpan[3] = {10, 10, 10};
	sprite_prep.info.drawMode = SPRITE_TYPE_BILLBOARD;
	sprite_prep.info.drawOnce = 1;
	sprite_prep.info.mesh = 0;
	sprite_prep.info.sorted = 0;
	add_to_sprite_list(intersection_pt, sprSpan, 'O', 5, sprite_prep, 0, 0);
	
	//So we have an intersection_pt and a determination if line of sight is blocked.
	//Now we need to derive a viewing angle difference via a simple dot product.
	//Positive numbers are co-aligned (so +1 is facing perfectly). Negative is facing away.
	//If the actor is looking, it will see the player in all positive numbers.
	//If the actor is not looking, it will only see the player in numbers > 49152.
	//Note that vertical difference is not accounted for yet. It ought to be.
	
	int vec_dot = fxdot(act->box->UVNZ, vec_norm);

	// nbg_sprintf_decimal(5, 11, vec_norm[X]);
	// nbg_sprintf_decimal(5, 12, vec_norm[Y]);
	// nbg_sprintf_decimal(5, 13, vec_norm[Z]);
	
	if(act->idleActionTimer <= 0)
	{
	act->idleActionTimer += 6<<16;	
	actor_set_animation_state(act, SHIFT_ANIM_IDLE);
		
	} else {
		
	act->idleActionTimer -= delta_time;	
	}
	
	//I need to program an event specific to the end of an animation. This would be a function pointer.
	//Concept:
	//AI starts looking at potential enemy target.
	//When AI is "locked" (i.e. looking at it directly), it plays the "Point" animation. "Locked"
	//This animation ends, then puts AI in a state where it will hold the "Point" pose and then runs evaluations on the threat.
	//For our test purposes, it will be a distance check. If you are close, the AI will change to "inCombat".
	if(!los_blocked)
	{
		if(vec_dot > 0)
		{
			//(note that rate is set to 0, this makes the actor turn)
			actorMoveToPos(act, intersection_pt, 0, act->box->radius[X]>>16);
		}
		
		if(vec_dot > 49152)
		{
			if(!act->info.flags.locked)
			{
				actor_set_animation_state(act, SHIFT_ANIM_SPOT);
				
			}
		}
		
		if(act->info.flags.locked)
		{
			//At this point, we would do a threat evaluation.
			actor_set_animation_state(act, SHIFT_POSE_SPOT);
			actor_threat_evaluation(act);
		}
		
		int dst[3] = {0,0,0};
		segment_to_vector(you.wpos, act->pos, dst);
		act->distanceToAggroTarget = crazy_length(dst);
		
	} else {
			if(act->aggroTimer <= 0)
			{
			act->info.flags.locked = 0;
			act->markedSector = INVALID_SECTOR;
			}
			act->info.flags.inCombat = 0;
			if(act->goalSector == act->curSector || act->atGoal)
			{
			act->aggroTimer -= delta_time;
			}
	}
	

	if(act->info.flags.inCombat)
	{
		actor_attack_evaluation(act);
		actor_set_animation_state(act, SHIFT_ANIM_AGGRO);
		act->aggroTimer = 10<<16;
		//If you are in the same sector as the actor, the actor will go directly to you.
		//If you are NOT in the same sector, guide the actor towards the sector generally.
		//In addition, do not repeat the guidance command unless the player changes sectors.
		if(act->curSector == you.curSector && act->nolosTimer < 0)
		{
		actorPopulateGoalInfo(act, you.wpos, you.curSector);
		} else if(you.curSector != act->goalSector)
		{
		get_floor_position_at_sector_center(you.curSector, intersection_pt);
			
		intersection_pt[Y] -= act->box->radius[Y];

		actorPopulateGoalInfo(act, intersection_pt, you.curSector);
		act->nolosTimer = 1<<16;
		}
	} else if(act->aggroTimer > 0 && act->markedSector == INVALID_SECTOR && act->atGoal)
	{
		//In case the aggroTimer is still positive, the actor is still aggro'd onto the player.
		//It should not know where the player is at this point.
		//Rather, it should pick a sector adjacent to the last sector the player was in that the actor is not currently in, and go there.
		//Later I am going to build "Wandering" or "Patrolling" logic so .. that'll be relevant to this.
		//Unlike wandering or patrolling, this will only be evaluated once.
		act->markedSector = act->goalSector;
		sct = &sectors[act->markedSector];
		short evaluations[sct->nbAdjacent];
		int nEval = 0;
		int randal = 0;
		for(int i = 0; i < sct->nbAdjacent; i++)
		{
			randal += getRandom();
			int sct_num = sct->pvs[i+1];
			evaluations[i] = 0;
			if(sct_num == act->curSector || sct_num == act->prevSector)
			{ //we need to find a way to clear the sectors which are valid path options before we exclude the ones which are not
				evaluations[i] = INVALID_SECTOR;
				nEval++;
			}
			//nbg_sprintf(15, 3+i, "rand(%i)", randal);
			if(randal >= 0 || nEval >= (sct->nbAdjacent-2))
			{
				if(evaluations[i] == INVALID_SECTOR) continue;
				get_floor_position_at_sector_center(sct_num, intersection_pt);
					
				intersection_pt[Y] -= act->box->radius[Y];
		
				actorPopulateGoalInfo(act, intersection_pt, sct_num);
				break;
			}
		}
		
			if(actor_id == (MAX_PHYS_PROXY-1))
			{
		//	nbg_sprintf(5, 9, "loc(%i)", act->info.flags.locked);
		//	nbg_sprintf(15, 9, "sctAt(%x)", act->curSector);
		//	nbg_sprintf(5, 10, "sctGl(%i)", act->goalSector);
		//	nbg_sprintf(15, 10, "lat(%i)", act->pathingLatch);
		//	nbg_sprintf(5, 11, "at(%i)", act->atGoal);
		//	nbg_sprintf_decimal(5, 12, act->aggroTimer);
		//	nbg_sprintf(15, 11, "hi(%i)", you.timeSinceWallHit);
			}
		
	}
	act->nolosTimer -= delta_time;
	
	if(actor_id == (MAX_PHYS_PROXY-1))
	{
	//nbg_sprintf(5, 9, "loc(%i)", act->info.flags.locked);
	//nbg_sprintf(15, 9, "sctAt(%x)", act->curSector);
	//nbg_sprintf(5, 10, "sctGl(%i)", act->goalSector);
	//nbg_sprintf(15, 10, "lat(%i)", act->pathingLatch);
	//nbg_sprintf(5, 11, "at(%i)", act->atGoal);
	//nbg_sprintf_decimal(5, 12, act->aggroTimer);
	//nbg_sprintf(15, 11, "hi(%i)", you.timeSinceWallHit);
	}
	
	//To get the player to collide back with an actor,
	//the collision ID needs to be present from the actor's box<->player collision.
	//This is currently reset as flush boxes happens after player collision, but before actor interaction.
	//We need to find a way to store this interaction specifically between the player and a box that is owned by an actor.
	
	
}

void	manage_actors(void)
{
	//Goal:
	//Check each actor in the actor list
	//If an actor is within a certain distance from the player, mark it active. Else, mark inactive, and continue.
	//If an actor's health is 0, mark it as not alive.
	//If an actor is not alive, mark it as not active.
	//If an actor is alive and active --
	// 1. Add the dV / dRot to velocity / rot, according to the timescale
	// 2. Add the velocity to the position, according to the timescale
	// 2a. Adjudicate the sector (grid) location of the actor
	// 3. Generate valid bounding box / rendering parameters for it
	// 4. Collision test the actor with the types that this type of actor should collide with
	// 5. Instigate the necessary collision response
	
	_actor * act;

	//////////////////////////////////////////////////////////////
	// Actor Data Population Loop
	//////////////////////////////////////////////////////////////
	for(int i = MAX_PHYS_PROXY; i > 0; --i)
	{
		
		act = &spawned_actors[i];
		
		//When an actor is spawned, alive or dead, it will be marked active.
		//Only certain game conditions (i.e. lifetime expired) will make it inactive.
		if(!act->info.flags.active) continue;

		if(sectorIsVisible[act->curSector])
		{

			//nbg_sprintf(5, 11, "ac_sct(%i)", act->curSector);
			///////////////////////////////////////////////
			//At this point, an actor should be alive and active.
			///////////////////////////////////////////////
			// Increase the velocity by the velocity change, multiplied by the timescale
			///////////////////////////////////////////////
			act->dV[X] -= fxm(act->velocity[X], act->totalFriction);
			act->dV[Y] -= fxm(act->velocity[Y], act->totalFriction);
			act->dV[Z] -= fxm(act->velocity[Z], act->totalFriction);
			act->velocity[X] += fxm(act->dV[X], time_fixed_scale);
			act->velocity[Y] += fxm(act->dV[Y], time_fixed_scale);
			act->velocity[Z] += fxm(act->dV[Z], time_fixed_scale);
			act->dV[X] = 0;
			act->dV[Y] = 0;
			act->dV[Z] = 0;
			///////////////////////////////////////////////
			// Position change
			///////////////////////////////////////////////
			act->pos[X] += fxm(act->velocity[X], time_fixed_scale);
			act->pos[Y] += fxm(act->velocity[Y], time_fixed_scale);
			act->pos[Z] += fxm(act->velocity[Z], time_fixed_scale);
			act->nextPos[X] = act->pos[X] + fxm(act->velocity[X], time_fixed_scale);
			act->nextPos[Y] = act->pos[Y] + fxm(act->velocity[Y], time_fixed_scale);
			act->nextPos[Z] = act->pos[Z] + fxm(act->velocity[Z], time_fixed_scale);

			///////////////////////////////////////////////
			// Rotation change
			///////////////////////////////////////////////
			act->rot[X] += act->dRot[X] * framerate;
			act->rot[Y] += act->dRot[Y] * framerate;
			act->rot[Z] += act->dRot[Z] * framerate;
			act->dRot[X] = 0;
			act->dRot[Y] = 0;
			act->dRot[Z] = 0;
			
			act->lifetime += delta_time;
			///////////////////////////////////////////////
			// (Rendered) Bound Box Generation
			///////////////////////////////////////////////
			if(objUP < MAX_PHYS_PROXY)
			{
				bound_box_starter.modified_box = &RBBs[objUP];
				bound_box_starter.x_location = act->pos[X];
				bound_box_starter.y_location = act->pos[Y];
				bound_box_starter.z_location = act->pos[Z];
				
				bound_box_starter.x_rotation = act->rot[X];
				bound_box_starter.y_rotation = act->rot[Y];
				bound_box_starter.z_rotation = act->rot[Z];
	
				bound_box_starter.x_radius = act->spawner->type.radius[X]<<16;
				bound_box_starter.y_radius = act->spawner->type.radius[Y]<<16;
				bound_box_starter.z_radius = act->spawner->type.radius[Z]<<16;
				
				RBBs[objUP].velocity[X] = act->velocity[X];
				RBBs[objUP].velocity[Y] = act->velocity[Y];
				RBBs[objUP].velocity[Z] = act->velocity[Z];
				
				makeBoundBox(&bound_box_starter, EULER_OPTION_XZY);
				RBBs[objUP].boxID = act->boxID;
				act->box = bound_box_starter.modified_box;
				act->actorID = i;
				////////////////////////////////////////////////////
				//Set the box status. This branch of the logic dictates the box is:
				// 1. Render-able
				// 2. Collidable
				// 3. May or may not emit light
				// 7. Belongs to <actor number>
				////////////////////////////////////////////////////
				if(act->info.flags.alive)
				{
				RBBs[objUP].status[0] = 'R';
				RBBs[objUP].status[1] = 'C';
				RBBs[objUP].status[2] = 'N';
				} else {
				RBBs[objUP].status[0] = 'R';
				RBBs[objUP].status[1] = 'N';
				RBBs[objUP].status[2] = 'N';
				}
				RBBs[objUP].status[6] = i;
				//This array is meant on a list where iterative searches can find the right object in the entire declared list.
				activeObjects[objUP] = act->boxID;
				//This array is meant as a list where iterative searches find the entity type drawn.
				objPREP[objUP] = act->entity_ID;
				objUP++;
			} else {
				act->actorID = -1;
				continue;
			}
			

		}
	}
	//////////////////////////////////////////////////////////////
	// Actor Collision\Activity Loop
	//////////////////////////////////////////////////////////////
	for(int i = MAX_PHYS_PROXY; i > 0; --i)
	{
		
		act = &spawned_actors[i];
		//When an actor is spawned, alive or dead, it will be marked active.
		//Only certain game conditions (i.e. lifetime expired) will make it inactive.
		if(!act->info.flags.active) continue;
		
		if(sectorIsVisible[act->curSector])
		{
			
			if(!act->info.flags.alive)
			{
				act->idleActionTimer -= delta_time;
				actor_set_animation_state(act, SHIFT_POSE_DEAD);
				if(act->idleActionTimer <= 0)
				{
					//After-death lifetime is expired. Kill the actor.
					act->info.flags.active = 0;
					act->spawner->type.ext_dat |= SPAWNER_DISABLED;
				}
			}
			//In such case where an actor's health is zero or negative, we want to mark it as not-alive, but otherwise continue to evaluate it for at least this frame.
			//Actors which are not alive should: Not collide, not path, not look. Only animate, then shortly, be removed.
			if(act->health <= 0 && act->info.flags.alive)
			{
				act->info.flags.alive = 0;
				act->idleActionTimer = 15<<16;
				actor_set_animation_state(act, SHIFT_ANIM_DEAD);
			}

			//nbg_sprintf(3, 18, "a(%i)", act->boxID);
			//nbg_sprintf(3, 19, "d(%i)", i);
			////////////////////////////////////////////////////
			//Before we progress to the rules applied to all actors,
			//we need a part here where the behaviors of each actor is implemented.
			//this also includes the collision tests and responses to them.
			////////////////////////////////////////////////////
			// Settle current actor's line table (for collision)
			for(int s = 0; s < 3; s++)
			{
			cur_actor_line_table.xp0[s] = act->pos[s] + act->box->Xplus[s] + fxm(act->velocity[s], time_fixed_scale);
			cur_actor_line_table.xp1[s] = act->pos[s] + act->box->Xneg[s] + fxm(act->velocity[s], time_fixed_scale);
			
			cur_actor_line_table.yp0[s] = act->pos[s] + act->box->Yplus[s] + fxm(act->velocity[s], time_fixed_scale);
			cur_actor_line_table.yp1[s] = act->pos[s] + act->box->Yneg[s] + fxm(act->velocity[s], time_fixed_scale);
			
			cur_actor_line_table.zp0[s] = act->pos[s] + act->box->Zplus[s] + fxm(act->velocity[s], time_fixed_scale);
			cur_actor_line_table.zp1[s] = act->pos[s] + act->box->Zneg[s] + fxm(act->velocity[s], time_fixed_scale);
			}
			if(act->box->status[3] != 'B')
			{
				finalize_collision_proxy(act->box);
				
				act->dirUV[X] = 0;
				act->dirUV[Y] = 0;
				act->dirUV[Z] = 0;
				quick_normalize(act->velocity, act->dirUV);
				//The path delta (guidance vector) uses 0 for the Y axis to represent the actor's inability to go up.
				//A more graceful way to do this would be to multiply each input by the actor's traversal limitations.
				int path_delta[3] = {(act->pathTarget[X] - act->pos[X]), 0, (act->pathTarget[Z] - act->pos[Z])};
				quick_normalize(path_delta, act->pathUV);
				
			}
			
			if(act->info.flags.alive)
			{
				//Special note: The collision system is using next-frame position, so the sector system must also use next-frame position.
				int sectorNow = broad_phase_sector_finder(cur_actor_line_table.yp1, levelPos, &sectors[act->curSector]);
				if(sectorNow != act->curSector)
				{
					act->prevSector = act->curSector;
					act->curSector = sectorNow;
				}
				
				if(act->info.flags.movedUnrendered && act->curSector == INVALID_SECTOR)
				{
				//In case an actor ended up out of bounds (in invalid sector) when it had previously moved while unrendered,
				//we need to move it to the nearest navigation point of its current path target.
				//It is also important to note that this will pretty much always happen if the actor has to move up or down towards its goal.
				actorReturnToPathNode(i);
				act->info.flags.movedUnrendered = 0;
				//CONTINUE, don't process collision checks!
				continue;
				}
				
				//this is going to get very expensive, because we must:
				//you know what, let's use this opportunity to develop the simplified collision system as axis-aligned collision
				for(int c = 0; c < MAX_PHYS_PROXY; c++)
				{
					//nbg_sprintf(0, 0, "(PHYS)"); //Debug ONLY
					if(RBBs[c].status[1] != 'C') continue;
					if(dWorldObjects[activeObjects[c]].curSector != act->curSector) continue;
					unsigned short edata = dWorldObjects[activeObjects[c]].type.ext_dat;
					unsigned short boxType = edata & (0xF000);
					//Check if object # is a collision-approved type
					switch(boxType)
					{
						case(OBJPOP):
						case(SPAWNER):
						actor_collide_boxes(act, &RBBs[c], act->box, &cur_actor_line_table, edata);
						break;
						case(ITEM | OBJPOP):
	
						break;
						case(BUILD | OBJPOP):
						if(actor_per_polygon_collision(act, &cur_actor_line_table, &entities[dWorldObjects[activeObjects[c]].type.entity_ID], RBBs[c].pos))
						{
							act->box->surfID = RBBs[c].boxID;
						}
						if(act->info.flags.hitWall)
						{
							RBBs[c].collisionID = act->box->boxID;
							act->box->collisionID = RBBs[c].boxID;
						}
						//In the "Build" type, special collision handling will be present for Movers. Atleast, that's intended.
						break;
						default:
						break;
					}
				}
			}
			//Sector Collision
			_sector * sct = &sectors[act->curSector];
			//Rather than check everything in the sector's PVS for collision,
			//we will only check the sector itself + primary adjacents.
			//for(int s = 0; s < (sct->nbAdjacent+1); s++)
			//{
				actor_sector_collision(i, &cur_actor_line_table, sct, levelPos);
			//}
			
			actor_per_object_processing(act);
			
			
			//Debug
			// act->pathTarget[X] = act->pathGoal[X];
			// act->pathTarget[Y] = act->pathGoal[Y];
			// act->pathTarget[Z] = act->pathGoal[Z];
			
			if(!act->info.flags.hitFloor)
			{
				act->dV[Y] += GRAVITY;
				act->totalFriction = 1024;
			} else {
				act->velocity[Y] = 0;
				
				act->pos[X] = act->floorPos[X];
				act->pos[Y] = act->floorPos[Y] - (act->box->radius[Y] - (1<<16));
				act->pos[Z] = act->floorPos[Z];
				
				if(act->info.flags.alive)
				{
					if(!act->atGoal)
					{
						act->info.flags.losTarget = actorCheckPathOK(act, act->pathUV);
						if(!act->info.flags.losTarget)
						{
							findPathTo(act->goalSector, i);
						}
						
					} else {
						act->goalSector = INVALID_SECTOR;
						
						act->pathingFrom[X] = act->pos[X];
						act->pathingFrom[Y] = act->pos[Y];
						act->pathingFrom[Z] = act->pos[Z];
					}
					// nbg_sprintf(20, 16, "cur(%i)", act->curSector);
					// nbg_sprintf(20, 17, "gol(%i)", act->goalSector);
					//nbg_sprintf(20, 15, "(%i)", act->atGoal);
					//nbg_sprintf(20, 15, "nodes(%i)", pathing->count[act->curSector][act->goalSector]);
					
					// nbg_sprintf_decimal(3, 10, act->pathTarget[X]);                     
					// nbg_sprintf_decimal(3, 11, act->pathTarget[Y]);                       
					// nbg_sprintf_decimal(3, 12, act->pathTarget[Z]);
					
					// nbg_sprintf(3, 10, "x(%i)", act->dirUV[X]);                     
					// nbg_sprintf(3, 11, "y(%i)", act->dirUV[Y]);                       
					// nbg_sprintf(3, 12, "z(%i)", act->dirUV[Z]);
					
					// spr_sprintf_decimal(24, 24, act->dirUV[X]);                     
					// spr_sprintf_decimal(24, 36, act->dirUV[Y]);                       
					// spr_sprintf_decimal(24, 48, act->dirUV[Z]);
					
					// nbg_sprintf_decimal(3, 13, fxdot(act->pathUV, act->pathUV));
					
					// nbg_sprintf(5, 10, "los(%i)", act->info.flags.losTarget);

					//nbg_sprintf_decimal(5, 12, act->pos[X]);
					//nbg_sprintf_decimal(5, 13, act->pos[Y]);
					//nbg_sprintf_decimal(5, 14, act->pos[Z]);
					
					act->totalFriction = 32768;
					if(!act->atGoal) checkInPathSteps(i);
					actor_idle_actions(i);
					//Add velocity of surface
					if(act->box->surfID != INVALID_SECTOR)
					{
						_boundBox * on_box = &RBBs[dWorldObjects[act->box->surfID].bbnum];
						act->pos[X] += on_box->velocity[X];
						act->pos[Y] += on_box->velocity[Y];
						act->pos[Z] += on_box->velocity[Z];
						
						// spr_sprintf_decimal(50, 20, on_box->velocity[X]);
						// spr_sprintf_decimal(50, 33, on_box->velocity[Y]);
						// spr_sprintf_decimal(50, 46, on_box->velocity[Z]);
						//spr_sprintf(100, 20, "abn:%i", dWorldObjects[act->box->surfID].bbnum);
					}
				}
			}
			
			if(act->spawnTimer > ACTOR_SPAWN_STUN_TIME)
			{
				act->box->animation = adjudicate_actor_animation_queue(act);
			} else {
				act->spawnTimer += delta_time;
			}
			// active_lights[0].pos[X] = -act->pos[X];
			// active_lights[0].pos[Y] = -act->pos[Y];
			// active_lights[0].pos[Z] = -act->pos[Z];
			
			
			
			//nbg_sprintf(5, 13, "ani(%x)", act->box->animation);
			act->info.flags.hitFloor = 0;
			act->info.flags.movedUnrendered = 0;
			//Hmm...
			// entities[act->entity_ID].prematrix = (FIXED *)act->box;
			// meshAnimProcessing((animationControl*)act->box->animation, &entities[act->entity_ID], 0);
			// msh2DrawModel(&entities[act->entity_ID], (MATRIX*)&world_box);
			
		} else {
		
			if(act->curSector == INVALID_SECTOR)
			{
				act->curSector = broad_phase_sector_finder(act->pos, levelPos, &sectors[act->curSector]);
			}
			
			if(!act->atGoal && act->goalSector != INVALID_SECTOR && act->info.flags.alive)
			{
				//In case the actor has a path and is not currently at its goal, we want to silently move it towards its path goal.
				//We will have to build a special exception case where the actor may end up out of bounds because there are no collision checks made in this case.
							///////////////////////////////////////////////
							//At this point, an actor should be alive and active.
							///////////////////////////////////////////////
							// Increase the velocity by the velocity change, multiplied by the timescale
							///////////////////////////////////////////////
							act->dV[X] -= fxm(act->velocity[X], act->totalFriction);
							act->dV[Y] -= fxm(act->velocity[Y], act->totalFriction);
							act->dV[Z] -= fxm(act->velocity[Z], act->totalFriction);
							act->velocity[X] += fxm(act->dV[X], time_fixed_scale);
							act->velocity[Y] += fxm(act->dV[Y], time_fixed_scale);
							act->velocity[Z] += fxm(act->dV[Z], time_fixed_scale);
							act->dV[X] = 0;
							act->dV[Y] = 0;
							act->dV[Z] = 0;
							///////////////////////////////////////////////
							// Position change
							///////////////////////////////////////////////
							act->pos[X] += fxm(act->velocity[X], time_fixed_scale);
							act->pos[Y] += fxm(act->velocity[Y], time_fixed_scale);
							act->pos[Z] += fxm(act->velocity[Z], time_fixed_scale);
							act->nextPos[X] = act->pos[X] + fxm(act->velocity[X], time_fixed_scale);
							act->nextPos[Y] = act->pos[Y] + fxm(act->velocity[Y], time_fixed_scale);
							act->nextPos[Z] = act->pos[Z] + fxm(act->velocity[Z], time_fixed_scale);
				
							///////////////////////////////////////////////
							// Rotation change
							///////////////////////////////////////////////
							act->rot[X] += act->dRot[X] * framerate;
							act->rot[Y] += act->dRot[Y] * framerate;
							act->rot[Z] += act->dRot[Z] * framerate;
							act->dRot[X] = 0;
							act->dRot[Y] = 0;
							act->dRot[Z] = 0;
							
							act->info.flags.movedUnrendered = 1;
							checkInPathSteps(i);
							if(act->atGoal) act->curSector = act->goalSector;
							
			}
		
		}
	
	}
	
	
}

void	init_actors(void)
{
	for(int i = 0; i < MAX_PHYS_PROXY; i++)
	{
		_actor * act = &spawned_actors[i];
		act->health = 0;
		act->maxHealth = 0;
		act->curSector = INVALID_SECTOR;
		act->prevSector = INVALID_SECTOR;
		
		act->info.flags.alive = 0;
		act->info.flags.active = 0;
		act->info.flags.inCombat = 0;
		act->info.flags.onPathNode = 0;
		
	}
	
	
}