#pragma once

// The native 131-float observation builder (RULES.md R6/R8), written from the contract's slot rules
// (BoxContract.gen.h). It is this repo's own implementation; the evidence that it is right is that it reproduces
// UNITE's golden_role_obs.npz to 1e-5 (PoBox.RoleObs.Golden in BoxTests.cpp). Allocates nothing.

#include "CoreMinimal.h"
#include "BoxContract.gen.h"

namespace BoxRoleObs
{
	/**
	 * Build one observation.
	 * JointPos / JointVel: raw q and qd per ROLE (contract canonical order); masked roles are ignored (stay 0).
	 * PelvisQuat: (w, x, y, z) MuJoCo. PelvisAngVel: free-joint angular velocity (already body frame).
	 * PrevAction: the raw policy output of the previous step, role order (0 after reset).
	 * Cmd: vx, vy (m/s), wz (rad/s). GaitPhase: p in [0, 1); the [sin, cos] pair is zeroed while |Cmd| < 0.1.
	 */
	void Build(const double JointPos[BoxContract::NRoles], const double JointVel[BoxContract::NRoles],
		const double PelvisQuat[4], const double PelvisAngVel[3], const float PrevAction[BoxContract::NRoles],
		const float Cmd[3], double GaitPhase, float Out[BoxContract::NObs]);

	/** (0, 0, -1) expressed in the body frame: R^T g, with MuJoCo's quaternion-to-matrix rule. */
	void ProjectedGravity(const double Quat[4], double Out[3]);
}
