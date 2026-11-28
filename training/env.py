"""The footwork training env: the Unitree R1 A5 on real-Earth terrain (RULES.md R35-R38, docs/TRAINING-ENV.md).

Every number below the line "from the envelope" is read from training-envelope.json through contract.load_envelope();
every interface number comes from contract.interface(). The env never retypes either.

  R36  episode 20 s (in [10, 30]); timeout = truncation; fall = pelvis height above the terrain < 0.55 x home or
       |projected_gravity_z| < 0.3; reset: full yaw circle, roll/pitch, joint and base noise inside the limits;
       commands resampled every U(4, 10) s.
  R37  every randomisation_min parameter, each range = the envelope's (contains it), observation noise = the minimum
       sigma; latency is a real delay line of physics substeps; terrain is a heightfield rewritten each episode.
  R38  the ten core reward terms, reference weights, each returned separately (logged as r_<term>).

``VecEnv`` runs N workers (processes), each stepping K envs; ``Env`` is one env and is used directly by eval.py.
"""

from __future__ import annotations

import math
import multiprocessing as mp
from collections import deque
from dataclasses import dataclass, field

import mujoco
import numpy as np

import contract
from role_obs import RoleObs, projected_gravity

SCENE = contract.ROOT / "training" / "assets" / "train_terrain.xml"
EPISODE_S = 20.0
RESET = {"roll_pitch_max_rad": 0.05, "joint_std_rad": 0.02, "base_pos_std_m": 0.01}  # checked <= envelope limits
STAND_SHARE = 0.2  # share of command draws that are exactly zero (stand)
FIELD_LIMIT_M = 9.0  # leaving the 20 m heightfield is a truncation
CORE_TERMS = (
    "alive",
    "track_lin_vel_xy",
    "track_ang_vel_z",
    "upright",
    "ang_vel_xy",
    "action_l2",
    "action_rate",
    "torque_l2",
    "joint_limit",
    "fall",
)
NOMINAL = {"floor_friction": 0.8, "action_latency_ms": 10.0}  # the ring (world.json) and the R1's measured latency


@dataclass
class EnvConfig:
    """randomise=False gives the nominal world; overrides pin single parameters (the eval corners)."""

    randomise: bool = True
    obs_noise: bool = True
    overrides: dict = field(default_factory=dict)
    episode_s: float = EPISODE_S
    seed: int = 0


def ranges(env: dict) -> dict:
    """The randomisation ranges this env uses: exactly the envelope minimum (so they contain it)."""
    return {k: [float(v[0]), float(v[1])] for k, v in env["randomisation_min"].items() if not k.startswith("_")}


def obs_noise_std(env: dict) -> dict:
    return {k: float(v) for k, v in env["obs_noise_min_std"].items() if not k.startswith("_")}


def check_reset_limits(env: dict) -> None:
    lim = env["env"]["reset"]
    assert RESET["roll_pitch_max_rad"] <= lim["roll_pitch_max_rad"]
    assert RESET["joint_std_rad"] <= lim["joint_std_rad_max"]
    assert RESET["base_pos_std_m"] <= lim["base_pos_std_m_max"]
    lo, hi = env["env"]["episode_s"]
    assert lo <= EPISODE_S <= hi


def quat_from_euler(roll, pitch, yaw):
    cr, sr, cp, sp, cy, sy = (math.cos(roll / 2), math.sin(roll / 2), math.cos(pitch / 2), math.sin(pitch / 2),
                              math.cos(yaw / 2), math.sin(yaw / 2))
    return np.array([cr * cp * cy + sr * sp * sy, sr * cp * cy - cr * sp * sy, cr * sp * cy + sr * cp * sy,
                     cr * cp * sy - sr * sp * cy])


class Env:
    """One R1 on its own model copy (so every physical parameter can be randomised independently)."""

    def __init__(self, cfg: EnvConfig, iface=None, envelope=None):
        self.cfg = cfg
        self.iface = iface or contract.interface()
        self.envl = envelope or contract.load_envelope()
        check_reset_limits(self.envl)
        self.rng = np.random.default_rng(cfg.seed)
        self.R = ranges(self.envl)
        self.noise = obs_noise_std(self.envl)
        rew = self.envl["reward"]
        self.w = {k: float(rew["reference_weights"][k]) for k in CORE_TERMS}
        assert set(rew["core_terms"]) == set(CORE_TERMS)
        term = self.envl["env"]["termination"]
        self.fall_height_frac = float(term["fall_height_frac"])
        self.fall_upright_min = float(term["fall_upright_min"])
        self.resample_s = [float(x) for x in self.envl["env"]["command_resample_s"]]
        self.yaw_range = [float(x) for x in self.envl["env"]["reset"]["yaw_rad"]]

        m = self.m = mujoco.MjModel.from_xml_path(str(SCENE.resolve()))
        self.d = mujoco.MjData(m)
        if abs(m.opt.timestep - self.iface.timestep) > 1e-12:
            raise contract.ContractError("scene timestep != contract")
        self.obs_builder = RoleObs(self.iface)
        n = self.iface.n_roles
        T = mujoco.mjtObj
        self.act_id = np.full(n, -1)
        self.qadr = np.full(n, -1)
        self.vadr = np.full(n, -1)
        for i in range(n):
            if self.iface.actuator[i]:
                self.act_id[i] = mujoco.mj_name2id(m, T.mjOBJ_ACTUATOR, self.iface.actuator[i])
                j = mujoco.mj_name2id(m, T.mjOBJ_JOINT, self.iface.joint[i])
                if self.act_id[i] < 0 or j < 0:
                    raise contract.ContractError(f"role {self.iface.roles[i]}: actuator/joint missing in the scene")
                self.qadr[i], self.vadr[i] = m.jnt_qposadr[j], m.jnt_dofadr[j]
        self.mapped = np.where(self.act_id >= 0)[0]
        self.home = m.key_qpos[0].copy()
        self.home_z = float(self.home[2])
        self.pelvis = mujoco.mj_name2id(m, T.mjOBJ_BODY, self.iface.root_body)
        self.torso = mujoco.mj_name2id(m, T.mjOBJ_BODY, "torso_link")
        self.floor = mujoco.mj_name2id(m, T.mjOBJ_GEOM, "floor")
        self.creature_bodies = np.array([b for b in range(1, m.nbody) if m.body_rootid[b] == self.pelvis])
        self.hinge_dofs = np.array([m.jnt_dofadr[j] for j in range(m.njnt) if m.jnt_type[j] == mujoco.mjtJoint.mjJNT_HINGE])
        self.base = {
            "body_mass": m.body_mass.copy(),
            "body_inertia": m.body_inertia.copy(),
            "body_ipos": m.body_ipos.copy(),
            "geom_friction": m.geom_friction.copy(),
            "gainprm": m.actuator_gainprm.copy(),
            "biasprm": m.actuator_biasprm.copy(),
            "forcerange": m.actuator_forcerange.copy(),
            "frictionloss": m.dof_frictionloss.copy(),
            "armature": m.dof_armature.copy(),
        }
        self.limit_force = np.abs(self.base["forcerange"][:, 1]).copy()  # the actuator limit, for peak torque
        self.inv_limit = 1.0 / self.limit_force
        hf = m.hfield_size[0]
        self.hf_rx, self.hf_ry, self.hf_z = float(hf[0]), float(hf[1]), float(hf[2])
        self.hf_n = int(m.hfield_nrow[0])
        self.ctrl_steps = self.iface.decimation
        self.ep_steps = int(round(cfg.episode_s / self.iface.control_dt))
        self.prev_action = np.zeros(n)
        self.reset()

    # ------------------------------------------------------------------------------------------ parameters

    def _u(self, key, size=None):
        lo, hi = self.R[key]
        return self.rng.uniform(lo, hi, size)

    def _param(self, key, nominal, size=None):
        """A randomised draw, or the nominal value, or a pinned override (eval corner)."""
        if key in self.cfg.overrides:
            v = float(self.cfg.overrides[key])
            return np.full(size, v) if size else v
        if self.cfg.randomise:
            return self._u(key, size)
        return np.full(size, nominal) if size else nominal

    def _terrain(self):
        n, rx = self.hf_n, self.hf_rx
        slope_deg = self._param("terrain_slope_max_deg", 0.0)
        rough = self._param("terrain_rough_max_m", 0.0)
        if not hasattr(self, "_grid"):
            xs = np.linspace(-rx, rx, n)
            self._grid = np.meshgrid(xs, xs)  # row = y, col = x (MuJoCo hfield layout)
        X, Y = self._grid
        heading = self.rng.uniform(-math.pi, math.pi)
        k = math.tan(math.radians(slope_deg))
        h = (k * math.cos(heading)) * X + (k * math.sin(heading)) * Y
        if rough > 0:
            h += self.rng.random(h.shape) * rough
        h = h - h.min()
        if h.max() > self.hf_z:
            raise contract.ContractError("terrain exceeds the heightfield elevation range")
        self.m.hfield_data[:] = (h / self.hf_z).ravel()
        self.terrain = h

    def terrain_height(self, x, y) -> float:
        n, rx, ry = self.hf_n, self.hf_rx, self.hf_ry
        fx = np.clip((x + rx) / (2 * rx) * (n - 1), 0, n - 1.000001)
        fy = np.clip((y + ry) / (2 * ry) * (n - 1), 0, n - 1.000001)
        i, j = int(fy), int(fx)
        ty, tx = fy - i, fx - j
        h = self.terrain
        return float(
            (1 - ty) * ((1 - tx) * h[i, j] + tx * h[i, j + 1]) + ty * ((1 - tx) * h[i + 1, j] + tx * h[i + 1, j + 1])
        )

    def _randomise(self):
        m, b = self.m, self.base
        fr = b["geom_friction"].copy()
        fr[self.floor, 0] = self._param("floor_friction", NOMINAL["floor_friction"])
        m.geom_friction[:] = fr
        nb = len(self.creature_bodies)
        mass = b["body_mass"].copy()
        inertia = b["body_inertia"].copy()
        s = self._param("body_mass_scale", 1.0, nb)
        mass[self.creature_bodies] *= s
        inertia[self.creature_bodies] *= s[:, None]
        payload = self._param("base_payload_kg", 0.0)
        m0 = mass[self.torso]
        mass[self.torso] = max(0.1, m0 + payload)
        inertia[self.torso] *= mass[self.torso] / m0
        m.body_mass[:] = mass
        m.body_inertia[:] = inertia
        ipos = b["body_ipos"].copy()
        ipos[self.torso] += self._param("com_offset_m", 0.0, 3)
        m.body_ipos[:] = ipos
        nu = m.nu
        kp = self._param("kp_scale", 1.0, nu)
        kd = self._param("kd_scale", 1.0, nu)
        g, bi = b["gainprm"].copy(), b["biasprm"].copy()
        g[:, 0] *= kp
        bi[:, 1] *= kp
        bi[:, 2] *= kd
        m.actuator_gainprm[:] = g
        m.actuator_biasprm[:] = bi
        m.actuator_forcerange[:] = b["forcerange"] * self._param("motor_strength_scale", 1.0, nu)[:, None]
        fl, ar = b["frictionloss"].copy(), b["armature"].copy()
        fl[self.hinge_dofs] *= self._param("joint_friction_scale", 1.0, len(self.hinge_dofs))
        ar[self.hinge_dofs] *= self._param("armature_scale", 1.0, len(self.hinge_dofs))
        m.dof_frictionloss[:] = fl
        m.dof_armature[:] = ar
        self.encoder_bias = self._param("joint_offset_rad", 0.0, self.iface.n_roles)
        lat_ms = self._param("action_latency_ms", NOMINAL["action_latency_ms"])
        self.latency_substeps = int(round(lat_ms / (1000.0 * self.iface.timestep)))
        self.gyro_bias = self._param("imu_gyro_bias_rad_s", 0.0, 3)
        self.push_max = self._param("push_max_mps", 0.0)
        self._terrain()

    # ------------------------------------------------------------------------------------------ episode

    def _resample_command(self):
        cr = contract.APP["command_ranges"]
        if self.rng.random() < STAND_SHARE:
            self.command = np.zeros(3)
        else:
            self.command = np.array([self.rng.uniform(*cr["vx"]), self.rng.uniform(*cr["vy"]), self.rng.uniform(*cr["wz"])])
        self.next_command_t = self.t + self.rng.uniform(*self.resample_s)

    def _next_push(self):
        lo, hi = self.R["push_interval_s"]
        if "push_interval_s" in self.cfg.overrides:
            lo = hi = float(self.cfg.overrides["push_interval_s"])
        self.next_push_t = self.t + self.rng.uniform(lo, hi)

    def reset(self):
        m, d = self.m, self.d
        self._randomise()
        mujoco.mj_setConst(m, d)
        mujoco.mj_resetData(m, d)
        q = self.home.copy()
        yaw = self.rng.uniform(*self.yaw_range)
        rp = self.rng.uniform(-RESET["roll_pitch_max_rad"], RESET["roll_pitch_max_rad"], 2)
        q[3:7] = quat_from_euler(rp[0], rp[1], yaw)
        q[0:2] = self.rng.normal(0.0, RESET["base_pos_std_m"], 2)
        q[2] = self.home_z + self.terrain_height(q[0], q[1]) + self.rng.normal(0.0, RESET["base_pos_std_m"]) + 0.01
        q[7:] += self.rng.normal(0.0, RESET["joint_std_rad"], m.nq - 7)
        d.qpos[:] = q
        d.qvel[:] = 0.0
        self.t = 0.0
        self.steps = 0
        self.prev_action = np.zeros(self.iface.n_roles)
        self.target = self.iface.default.copy()
        self.delay = deque([self.target.copy()] * self.latency_substeps)
        d.ctrl[self.act_id[self.mapped]] = self.target[self.mapped]
        self._resample_command()
        self._next_push()
        self.prev_limit = np.zeros(self.iface.n_roles, dtype=bool)
        mujoco.mj_forward(m, d)
        return self.observe()

    # ------------------------------------------------------------------------------------------ io

    def targets(self, a) -> np.ndarray:
        """R7: ctrl = clip(default + clip(a)*action_scale, soft_lo, soft_hi); masked roles stay at default."""
        i = self.iface
        a = np.clip(np.asarray(a, dtype=np.float64), *i.action_clip)
        t = np.clip(i.default + a * i.action_scale, i.soft_lo, i.soft_hi)
        t[i.mask == 0] = i.default[i.mask == 0]
        return t

    def state(self):
        d = self.d
        q = np.zeros(self.iface.n_roles)
        dq = np.zeros(self.iface.n_roles)
        q[self.mapped] = d.qpos[self.qadr[self.mapped]]
        dq[self.mapped] = d.qvel[self.vadr[self.mapped]]
        return q, dq, d.qpos[3:7].copy(), d.qvel[3:6].copy()

    def gait_phase(self) -> float:
        return (self.t / contract.APP["gait_period_s"]) % 1.0

    def observe(self) -> np.ndarray:
        q, dq, quat, w = self.state()
        q = q + self.encoder_bias
        w = w + self.gyro_bias
        noisy = self.cfg.obs_noise or self.cfg.overrides.get("obs_noise") == "min_std"
        if noisy:
            r, s = self.rng, self.noise
            q = q + r.normal(0, s["joint_pos_rel"], q.shape)
            dq = dq + r.normal(0, s["joint_vel"], dq.shape)
            w = w + r.normal(0, s["base_ang_vel"], 3)
        obs = self.obs_builder.build(q, dq, quat, w, self.prev_action, self.command, self.gait_phase())
        if noisy:
            st, sz, sc = self.iface.slots["projected_gravity"]
            obs[st : st + sz] += (self.rng.normal(0, self.noise["projected_gravity"], sz) * sc).astype(np.float32)
        return obs

    # ------------------------------------------------------------------------------------------ step

    def step(self, a):
        """One 50 Hz policy step. Returns (obs, reward, terms, terminated, truncated, info)."""
        m, d, i = self.m, self.d, self.iface
        a = np.asarray(a, dtype=np.float64).reshape(-1)
        a = np.where(i.mask > 0, a, 0.0)
        self.target = self.targets(a)
        peak = 0.0
        for _ in range(self.ctrl_steps):
            if self.latency_substeps:
                self.delay.append(self.target.copy())
                applied = self.delay.popleft()
            else:
                applied = self.target
            d.ctrl[self.act_id[self.mapped]] = applied[self.mapped]
            mujoco.mj_step(m, d)
            peak = max(peak, (np.abs(d.actuator_force) * self.inv_limit).max())
        self.t += i.control_dt
        self.steps += 1

        if self.push_max > 0 and self.t >= self.next_push_t:
            ang = self.rng.uniform(-math.pi, math.pi)
            v = self.rng.uniform(0.0, self.push_max) if "push_max_mps" not in self.cfg.overrides else self.push_max
            d.qvel[0] += v * math.cos(ang)
            d.qvel[1] += v * math.sin(ang)
            self._next_push()
        if self.t >= self.next_command_t:
            self._resample_command()

        q, dq, quat, w_body = self.state()
        R = d.xmat[self.pelvis].reshape(3, 3)
        g = projected_gravity(quat)
        v_world = d.qvel[0:3]
        yaw = math.atan2(R[1, 0], R[0, 0])
        c, s = math.cos(yaw), math.sin(yaw)
        v_head = np.array([c * v_world[0] + s * v_world[1], -s * v_world[0] + c * v_world[1]])
        wz = float((R @ w_body)[2])
        height = float(d.qpos[2]) - self.terrain_height(d.qpos[0], d.qpos[1])
        fallen = height < self.fall_height_frac * self.home_z or abs(float(g[2])) < self.fall_upright_min
        mi = self.mapped
        past = np.zeros(i.n_roles, dtype=bool)
        past[mi] = (q[mi] < i.soft_lo[mi]) | (q[mi] > i.soft_hi[mi])
        hard = np.zeros(i.n_roles, dtype=bool)
        hard[mi] = (q[mi] <= i.range_lo[mi] + 1e-3) | (q[mi] >= i.range_hi[mi] - 1e-3)
        lin_err = float(np.linalg.norm(v_head - self.command[:2]))
        w = self.w
        terms = {
            "alive": w["alive"],
            "track_lin_vel_xy": w["track_lin_vel_xy"] * math.exp(-(lin_err**2) / 0.25),
            "track_ang_vel_z": w["track_ang_vel_z"] * math.exp(-((wz - self.command[2]) ** 2) / 0.25),
            "upright": w["upright"] * float(np.clip(abs(g[2]), 0.0, 1.0)),
            "ang_vel_xy": w["ang_vel_xy"] * float(w_body[0] ** 2 + w_body[1] ** 2),
            "action_l2": w["action_l2"] * float(np.sum(a**2)),
            "action_rate": w["action_rate"] * float(np.sum((a - self.prev_action) ** 2)),
            "torque_l2": w["torque_l2"] * float(np.sum(d.actuator_force**2)),
            "joint_limit": w["joint_limit"] * float(np.count_nonzero(past)),
            "fall": w["fall"] if fallen else 0.0,
        }
        self.prev_action = a
        off_field = max(abs(d.qpos[0]), abs(d.qpos[1])) > FIELD_LIMIT_M
        truncated = (self.steps >= self.ep_steps or off_field) and not fallen
        info = {
            "lin_vel_err": lin_err,
            "moving": float(np.linalg.norm(self.command)) >= 0.1,
            "peak_torque_frac": peak,
            "limit_hits": int(np.count_nonzero(hard & ~self.prev_limit)),
            "ep_len_s": self.t,
        "fell": bool(fallen),
            "nan": not np.all(np.isfinite(d.qpos)),
        }
        self.prev_limit = hard
        if info["nan"]:
            fallen = True
        return self.observe(), float(sum(terms.values())), terms, bool(fallen), bool(truncated), info


# ---------------------------------------------------------------------------------------------- vectorised


def _worker(conn, n, seed, cfg_kw):
    envs = [Env(EnvConfig(seed=seed + k, **cfg_kw)) for k in range(n)]
    nt = len(CORE_TERMS)
    while True:
        cmd, payload = conn.recv()
        if cmd == "reset":
            conn.send(np.stack([e.reset() for e in envs]))
        elif cmd == "step":
            obs = np.zeros((n, envs[0].iface.n_obs), np.float32)
            final = np.zeros_like(obs)
            rew = np.zeros(n, np.float32)
            terms = np.zeros((n, nt), np.float32)
            term = np.zeros(n, bool)
            trunc = np.zeros(n, bool)
            ep = []
            for k, e in enumerate(envs):
                o, r, t, te, tr, info = e.step(payload[k])
                rew[k] = r
                terms[k] = [t[x] for x in CORE_TERMS]
                term[k], trunc[k] = te, tr
                if te or tr:
                    final[k] = o
                    ep.append((info["ep_len_s"], bool(te)))
                    o = e.reset()
                obs[k] = o
            conn.send((obs, rew, terms, term, trunc, final, ep))
        elif cmd == "close":
            conn.close()
            return


class VecEnv:
    def __init__(self, workers: int, per_worker: int, seed: int = 0, **cfg_kw):
        ctx = mp.get_context("spawn")
        self.pipes, self.procs = [], []
        for w in range(workers):
            a, b = ctx.Pipe()
            p = ctx.Process(target=_worker, args=(b, per_worker, seed + 1000 * w, cfg_kw), daemon=True)
            p.start()
            self.pipes.append(a)
            self.procs.append(p)
        self.per = per_worker
        self.num_envs = workers * per_worker

    def reset(self):
        for p in self.pipes:
            p.send(("reset", None))
        return np.concatenate([p.recv() for p in self.pipes])

    def step(self, actions):
        for w, p in enumerate(self.pipes):
            p.send(("step", actions[w * self.per : (w + 1) * self.per]))
        out = [p.recv() for p in self.pipes]
        obs, rew, terms, term, trunc, final = (np.concatenate([o[i] for o in out]) for i in range(6))
        ep = [e for o in out for e in o[6]]
        return obs, rew, terms, term, trunc, final, ep

    def close(self):
        for p in self.pipes:
            try:
                p.send(("close", None))
            except (BrokenPipeError, OSError):
                pass
        for p in self.procs:
            p.join(timeout=5)
