#include "BoxRoleObs.h"

#include <cmath>

namespace BoxRoleObs
{
using namespace BoxContract;

void ProjectedGravity(const double Q[4], double Out[3])
{
	const double w = Q[0], x = Q[1], y = Q[2], z = Q[3];
	const double n = w * w + x * x + y * y + z * z;
	if (n < 1e-12) { Out[0] = 0; Out[1] = 0; Out[2] = -1; return; }
	const double s = 2.0 / n;
	// third row of R (R^T g with g = (0,0,-1) is minus the third row of R)
	const double R20 = s * (x * z - y * w), R21 = s * (y * z + x * w), R22 = 1 - s * (x * x + y * y);
	Out[0] = -R20; Out[1] = -R21; Out[2] = -R22;
}

void Build(const double JointPos[NRoles], const double JointVel[NRoles], const double PelvisQuat[4],
	const double PelvisAngVel[3], const float PrevAction[NRoles], const float Cmd[3], double GaitPhase, float Out[NObs])
{
	for (int32 i = 0; i < NObs; ++i) Out[i] = 0.f;
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (Mask[i] == 0.f) continue;
		Out[JointPosRelStart + i] = (float)(JointPos[i] - (double)Default[i]);
		Out[JointVelStart + i] = (float)(JointVel[i] * (double)JointVelScale);
		Out[PrevActionStart + i] = PrevAction[i];
	}
	for (int32 k = 0; k < 3; ++k) Out[BaseAngVelStart + k] = (float)(PelvisAngVel[k] * (double)BaseAngVelScale);
	double G[3];
	ProjectedGravity(PelvisQuat, G);
	for (int32 k = 0; k < 3; ++k) Out[ProjectedGravityStart + k] = (float)G[k];
	for (int32 k = 0; k < 3; ++k) Out[VelocityCommandsStart + k] = Cmd[k];
	const double Norm = std::sqrt((double)Cmd[0] * Cmd[0] + (double)Cmd[1] * Cmd[1] + (double)Cmd[2] * Cmd[2]);
	if (Norm >= 0.1)
	{
		Out[GaitPhaseStart] = (float)std::sin(2.0 * PI * GaitPhase);
		Out[GaitPhaseStart + 1] = (float)std::cos(2.0 * PI * GaitPhase);
	}
	for (int32 i = 0; i < NRoles; ++i) Out[RoleMaskStart + i] = Mask[i];
	// UNITE v3: 8 continuous morphology descriptors (replaced the v2 one-hot)
	for (int32 k = 0; k < MorphologyDescSize; ++k) Out[MorphologyDescStart + k] = MorphologyDesc[k] * MorphologyDescScale;
}
}
