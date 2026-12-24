/**
 * input_gyro.c - gyro aiming (padN_gyro): the sensor, its bias, the per-tick look delta.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- GYRO AIMING (padN_gyro, docs/port/sdl3-x64-migration.md 3.1) --------
 *
 * SDL's hidapi drivers report a gyro on DualShock 4, DualSense, Switch Pro and
 * Joy-Cons (nothing on Xbox pads). Samples arrive as
 * SDL_EVENT_GAMEPAD_SENSOR_UPDATE on the one thread that pumps SDL events
 * (inputEventWatch): each rate (rad/s) is integrated over the sensor's OWN
 * timestamps, never tick counts (tick-rate-binding.md), into a per-slot
 * degree sum under a spinlock. The sim tick takes the sum
 * (portInputMouseTickConsume, "overwrite, not accumulate") as mouse-style
 * yaw/pitch degrees (portInputGyroLookDeltaDeg) that bondview2.c adds to the
 * mouse's, so the game side never knows it is a gyro. A tick whose player is
 * not live (pause, cutscene, menu) discards the sum, never banks it.
 *
 * Axes in SDL's frame: x = pitch, y = yaw, z = roll. Signs follow the mouse:
 * +yaw = turn right, +pitch = look down (bondview2.c flips for UPRIGHT), so
 * turning the pad left (+y) yaws left.
 */
enum { GYRO_OFF, GYRO_ALWAYS, GYRO_AIM, GYRO_HOLD };   /* padN_gyro */
enum { GYROSPACE_YAW, GYROSPACE_LOCAL };               /* padN_gyro_space */
static const char *const sGyroModeNames[]  = { "off", "always", "aim", "hold" };
static const char *const sGyroSpaceNames[] = { "yaw", "local" };
#define GYRO_CAL_SEC       1.0f          /* calibration: this long still (sensor time, corrected)... */
#define GYRO_CAL_STILL     0.10f         /* ...under this rate magnitude (rad/s, ~6 deg/s)... */
#define GYRO_CAL_JITTER    0.015f        /* ...with every axis this close to the running mean (rad/s, ~0.9 deg/s) */
#define GYRO_DT_MAX        0.1f          /* a hitch longer than this integrates as this (s) */
#define GYRO_RAD2DEG       57.29578f
static int   s_GyroMode[INPUT_MAX_PADS];
static int   s_GyroSpace[INPUT_MAX_PADS];
static float s_GyroSensX[INPUT_MAX_PADS] = { 2.0f, 2.0f, 2.0f, 2.0f }; /* camera deg per pad deg */
static float s_GyroSensY[INPUT_MAX_PADS] = { 2.0f, 2.0f, 2.0f, 2.0f };
static int   s_GyroInvertY[INPUT_MAX_PADS];
static float s_GyroDeadzone[INPUT_MAX_PADS] = { 1.5f, 1.5f, 1.5f, 1.5f }; /* deg/s */
static char  s_GyroButtonTok[INPUT_MAX_PADS][16]; /* padN_gyro_button token; "" = the Aim row */
static PadMapEntry s_GyroButton[INPUT_MAX_PADS];
static float s_GyroBias[INPUT_MAX_PADS][3];       /* rad/s, taken off every sample (padN_gyro_bias) */
static int   s_GyroBiasSet[INPUT_MAX_PADS];
static int   s_GyroSensor[INPUT_MAX_PADS];        /* the SDL_SensorType enabled on the slot, 0 = none */
static int   s_GyroAimFed[INPUT_MAX_PADS];        /* padN_gyro=aim: the last tick's degrees went into the view (bondview2.c) */
/* event-watch state, under s_GyroLock */
static SDL_SpinLock s_GyroLock[INPUT_MAX_PADS];
static Uint64 s_GyroPrevNs[INPUT_MAX_PADS];       /* last sample's sensor_timestamp, 0 = none yet */
static Uint64 s_GyroPrevWallNs[INPUT_MAX_PADS];   /* ...and its common.timestamp (SDL_GetTicksNS, always ns) */
/* sensor_timestamp's unit, learned per slot: SDL documents ns, but the Steam
 * Deck hidapi driver (3.2.24) sends microseconds, which read 1000x too slow.
 * 0 = still learning (wall-clock deltas until then), else ns per sensor unit. */
static int    s_GyroTsUnit[INPUT_MAX_PADS];
static Uint64 s_GyroTsSensSum[INPUT_MAX_PADS];    /* deltas summed while learning */
static Uint64 s_GyroTsWallSum[INPUT_MAX_PADS];
static int    s_GyroTsN[INPUT_MAX_PADS];
static float  s_GyroAccX[INPUT_MAX_PADS];         /* degrees since the last consume */
static float  s_GyroAccY[INPUT_MAX_PADS];
/* TIME-ALIGNED RELEASE (Discord 2026-11-19: Always mode stuttered). A tick
 * used to take whatever samples the last pump happened to hold: a 250 Hz pad
 * at a 180 Hz tick gives 1 or 2 per tick, so the per-tick turn swung 2x. Now
 * each sample is placed on the wall clock by its sensor timestamp (the
 * smallest wall-minus-sensor offset seen, so queueing delay drops out), and a
 * tick releases the motion up to its own time: the samples' sum plus the last
 * rate held across the gap since the last sample (at most GYRO_HOLD_NS),
 * minus what the previous tick released ahead. Total motion is unchanged. */
#define GYRO_HOLD_NS 12000000ll
static Sint64 s_GyroOffNs[INPUT_MAX_PADS];        /* wall minus sensor time, ns; 0 = none yet */
static Sint64 s_GyroLastNs[INPUT_MAX_PADS];       /* the last sample's wall time, ns */
static float  s_GyroRateX[INPUT_MAX_PADS];        /* the last sample's rate, deg/s, deadzone applied */
static float  s_GyroRateY[INPUT_MAX_PADS];
static float  s_GyroAheadX[INPUT_MAX_PADS];       /* degrees the last tick released ahead of the samples */
static float  s_GyroAheadY[INPUT_MAX_PADS];
static int    s_GyroCalOn[INPUT_MAX_PADS];        /* averaging still samples into a new bias */
static float  s_GyroCalSec[INPUT_MAX_PADS];       /* seconds of stillness summed (corrected dt) */
static double s_GyroCalSum[INPUT_MAX_PADS][3];
static int    s_GyroCalN[INPUT_MAX_PADS];
static int    s_GyroCalDone[INPUT_MAX_PADS];      /* a bias landed: the poll logs and stores it */
/* the sim tick's view */
static float s_GyroTickX[INPUT_MAX_PADS];         /* this tick's degrees, sensitivity applied */
static float s_GyroTickY[INPUT_MAX_PADS];
int   s_GyroHoldDown[INPUT_MAX_PADS];      /* the gyro button is down (the merge reads it) */

static int inputGyroWanted(int slot)
{
    return s_GyroMode[slot] != GYRO_OFF && s_Pads[slot] != NULL;
}

/* The slot's gyro applies now: a mode, and for hold its button. aim counts
 * (bondview2.c asks for insightaimmode itself). */
static int inputGyroLive(int slot)
{
    return s_GyroSensor[slot] != 0 && s_GyroMode[slot] != GYRO_OFF
        && (s_GyroMode[slot] != GYRO_HOLD || s_GyroHoldDown[slot]);
}

/* (re)start the still-average; under the lock */
static void inputGyroCalBegin(int slot)
{
    s_GyroCalOn[slot] = 1;
    s_GyroCalSec[slot] = 0.0f;
    s_GyroCalSum[slot][0] = s_GyroCalSum[slot][1] = s_GyroCalSum[slot][2] = 0.0;
    s_GyroCalN[slot] = 0;
}

/* Enable or disable the slot's gyro to match padN_gyro. Joy-Cons expose
 * GYRO_L / GYRO_R instead of GYRO; whichever the pad has first wins. */
void inputGyroApply(int slot)
{
    static const int want[] = { SDL_SENSOR_GYRO, SDL_SENSOR_GYRO_R, SDL_SENSOR_GYRO_L };
    SDL_Gamepad *gp = s_Pads[slot];
    int type = 0;
    int i;

    if (gp != NULL)
    {
        for (i = 0; i < 3 && type == 0; i++)
        {
            if (SDL_GamepadHasSensor(gp, (SDL_SensorType) want[i]))
            {
                type = want[i];
            }
        }
    }
    if (!inputGyroWanted(slot) || type == 0)
    {
        if (s_GyroSensor[slot] != 0 && gp != NULL)
        {
            SDL_SetGamepadSensorEnabled(gp, (SDL_SensorType) s_GyroSensor[slot], false);
            portConLogf("ge: input: player %d gyro off\n", slot + 1);
        }
        else if (inputGyroWanted(slot))
        {
            portConLogf("ge: input: player %d pad%d_gyro=%s but '%s' reports no gyro (Xbox pads have none; "
                        "PS4/PS5/Switch need [input] hidapi=1)\n",
                        slot + 1, slot + 1, sGyroModeNames[s_GyroMode[slot]], SDL_GetGamepadName(gp));
        }
        s_GyroSensor[slot] = 0;
        return;
    }
    if (s_GyroSensor[slot] == type)
    {
        return;   /* already on */
    }
    if (!SDL_SetGamepadSensorEnabled(gp, (SDL_SensorType) type, true))
    {
        portConLogf("ge: input: player %d gyro enable failed: %s\n", slot + 1, SDL_GetError());
        s_GyroSensor[slot] = 0;
        return;
    }
    SDL_LockSpinlock(&s_GyroLock[slot]);
    s_GyroSensor[slot] = type;
    s_GyroPrevNs[slot] = 0;
    s_GyroPrevWallNs[slot] = 0;
    s_GyroTsUnit[slot] = 0;
    s_GyroTsSensSum[slot] = s_GyroTsWallSum[slot] = 0;
    s_GyroTsN[slot] = 0;
    s_GyroAccX[slot] = s_GyroAccY[slot] = 0.0f;
    s_GyroOffNs[slot] = s_GyroLastNs[slot] = 0;
    s_GyroRateX[slot] = s_GyroRateY[slot] = s_GyroAheadX[slot] = s_GyroAheadY[slot] = 0.0f;
    inputGyroCalBegin(slot);   /* a fresh bias every open: it drifts with temperature */
    SDL_UnlockSpinlock(&s_GyroLock[slot]);
    portConLogf("ge: input: player %d gyro on (%s, %.0f Hz): mode %s, space %s, sens %.2f/%.2f, deadzone %.1f deg/s%s - "
                "hold the pad still a second to calibrate\n",
                slot + 1, (type == SDL_SENSOR_GYRO) ? "gyro" : (type == SDL_SENSOR_GYRO_R) ? "right Joy-Con" : "left Joy-Con",
                (double) SDL_GetGamepadSensorDataRate(gp, (SDL_SensorType) type),
                sGyroModeNames[s_GyroMode[slot]], sGyroSpaceNames[s_GyroSpace[slot]],
                (double) s_GyroSensX[slot], (double) s_GyroSensY[slot], (double) s_GyroDeadzone[slot],
                s_GyroBiasSet[slot] ? ", stored bias until then" : "");
}

void inputGyroClose(int slot)
{
    SDL_LockSpinlock(&s_GyroLock[slot]);
    s_GyroSensor[slot] = 0;   /* the handle is going: SDL drops the enable with it */
    s_GyroAccX[slot] = s_GyroAccY[slot] = 0.0f;
    s_GyroRateX[slot] = s_GyroRateY[slot] = s_GyroAheadX[slot] = s_GyroAheadY[slot] = 0.0f;
    s_GyroCalOn[slot] = 0;
    s_GyroCalDone[slot] = 0;
    SDL_UnlockSpinlock(&s_GyroLock[slot]);
    s_GyroTickX[slot] = s_GyroTickY[slot] = 0.0f;
    s_GyroHoldDown[slot] = 0;
    s_GyroAimFed[slot] = 0;
}

/* One SDL_EVENT_GAMEPAD_SENSOR_UPDATE, on the event-pump thread. */
void inputGyroSample(const SDL_GamepadSensorEvent *ev)
{
    const int slot = inputSlotForInstance(ev->which);
    float r[3];
    float mag, scale, dt, yaw, pitch;
    int i;

    if (slot < 0 || s_GyroSensor[slot] != ev->sensor)
    {
        return;
    }
    SDL_LockSpinlock(&s_GyroLock[slot]);
    /* time since the last sample: the sensor's clock once its unit is known,
     * the event's wall clock until then; the first sample sets, a hitch is capped */
    dt = 0.0f;
    if (s_GyroPrevNs[slot] != 0 && ev->sensor_timestamp > s_GyroPrevNs[slot]
        && ev->timestamp > s_GyroPrevWallNs[slot])
    {
        const Uint64 sens = ev->sensor_timestamp - s_GyroPrevNs[slot];
        const Uint64 wall = ev->timestamp - s_GyroPrevWallNs[slot];

        if (s_GyroTsUnit[slot] == 0 && wall < 1000000000ull)
        {   /* learn the unit over a run of samples: us reads ~1000x short of the wall clock */
            s_GyroTsSensSum[slot] += sens;
            s_GyroTsWallSum[slot] += wall;
            if (++s_GyroTsN[slot] >= 32 && s_GyroTsSensSum[slot] > 0)
            {
                s_GyroTsUnit[slot] = (s_GyroTsWallSum[slot] / s_GyroTsSensSum[slot] >= 30) ? 1000 : 1;
                if (s_GyroTsUnit[slot] != 1)
                {
                    portConLogf("ge: input: player %d gyro timestamps are microseconds (scaled)\n", slot + 1);
                }
            }
        }
        dt = (float) ((s_GyroTsUnit[slot] != 0) ? sens * (Uint64) s_GyroTsUnit[slot] : wall) * 1.0e-9f;
        if (dt > GYRO_DT_MAX) dt = GYRO_DT_MAX;
    }
    s_GyroPrevNs[slot] = ev->sensor_timestamp;
    s_GyroPrevWallNs[slot] = ev->timestamp;
    if (s_GyroTsUnit[slot] != 0)
    {   /* the sample's own time on the wall clock; the offset creeps up 1 us a
         * sample so a drifting sensor clock is followed */
        const Sint64 sens = (Sint64) (ev->sensor_timestamp * (Uint64) s_GyroTsUnit[slot]);
        const Sint64 off = (Sint64) ev->timestamp - sens;

        s_GyroOffNs[slot] = (s_GyroOffNs[slot] == 0 || off < s_GyroOffNs[slot] + 1000) ? off : s_GyroOffNs[slot] + 1000;
        s_GyroLastNs[slot] = sens + s_GyroOffNs[slot];
    }
    else
    {
        s_GyroLastNs[slot] = (Sint64) ev->timestamp;
    }
    if (s_GyroCalOn[slot])
    {   /* still = every axis of the RAW rate small AND steady: a slow pan is
         * small too, but a hand jitters more than this; a move restarts the second */
        int moving = 0;

        mag = SDL_sqrtf(ev->data[0] * ev->data[0] + ev->data[1] * ev->data[1] + ev->data[2] * ev->data[2]);
        if (mag > GYRO_CAL_STILL)
        {
            moving = 1;
        }
        for (i = 0; i < 3 && !moving && s_GyroCalN[slot] > 0; i++)
        {
            if (SDL_fabsf(ev->data[i] - (float) (s_GyroCalSum[slot][i] / s_GyroCalN[slot])) > GYRO_CAL_JITTER)
            {
                moving = 1;
            }
        }
        if (moving)
        {   /* the moving sample itself stays out of the average */
            inputGyroCalBegin(slot);
        }
        else
        {
            for (i = 0; i < 3; i++)
            {
                s_GyroCalSum[slot][i] += ev->data[i];
            }
            if (s_GyroCalN[slot]++ > 0)
            {
                s_GyroCalSec[slot] += dt;   /* the corrected dt, never raw timestamp differences */
            }
        }
        if (s_GyroCalSec[slot] >= GYRO_CAL_SEC && s_GyroCalN[slot] >= 16)
        {
            for (i = 0; i < 3; i++)
            {
                s_GyroBias[slot][i] = (float) (s_GyroCalSum[slot][i] / s_GyroCalN[slot]);
            }
            s_GyroBiasSet[slot] = 1;
            s_GyroCalOn[slot] = 0;
            s_GyroCalDone[slot] = 1;
        }
    }
    for (i = 0; i < 3; i++)
    {
        r[i] = ev->data[i] - s_GyroBias[slot][i];
    }
    /* rate deadzone (deg/s on the whole rate), ramping in over the next
     * deadzone's worth so a slow pan does not step; fast motion is untouched */
    mag = SDL_sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]) * GYRO_RAD2DEG;
    scale = 1.0f;
    if (s_GyroDeadzone[slot] > 0.0f)
    {
        if (mag < s_GyroDeadzone[slot])            scale = 0.0f;
        else if (mag < 2.0f * s_GyroDeadzone[slot]) scale = (mag - s_GyroDeadzone[slot]) / s_GyroDeadzone[slot];
    }
    yaw = -r[1];                            /* +y = pad turns left = yaw left */
    if (s_GyroSpace[slot] == GYROSPACE_LOCAL)
    {
        yaw -= r[2];                        /* local: rolling the pad steers too */
    }
    pitch = -r[0];                          /* +x = face tilts up = look up (mouse -dy) */
    s_GyroRateX[slot] = yaw * scale * GYRO_RAD2DEG;
    s_GyroRateY[slot] = pitch * scale * GYRO_RAD2DEG;
    s_GyroAccX[slot] += s_GyroRateX[slot] * dt;
    s_GyroAccY[slot] += s_GyroRateY[slot] * dt;
    SDL_UnlockSpinlock(&s_GyroLock[slot]);
}

/* The hold button, read in the merge like any mapped control: the token, or
 * the slot's Aim row (primary and alternates) when none is set. */
void inputGyroHoldPoll(int idx)
{
    SDL_Joystick *joy = (s_Joys[idx] != NULL) ? s_Joys[idx]
                      : (s_Pads[idx] != NULL) ? SDL_GetGamepadJoystick(s_Pads[idx]) : NULL;
    int down = 0;

    if (joy != NULL && s_GyroMode[idx] == GYRO_HOLD)
    {   /* the Gyro Hold bind (padN_gyro_hold, rebindable; Discord 2026-11-19)
         * wins when set, then the ini-only padN_gyro_button token, then Aim */
        const int row = PM_PORT_FIRST + PORTACT_GYRO_HOLD;
        int bound = (s_PadMap[idx][row].kind != 0);
        int a;

        for (a = 0; a < PM_MAX_ALT && !bound; a++)
        {
            bound = (s_PadMapAlt[idx][row][a].kind != 0);
        }
        down = bound                         ? inputControlDown(joy, idx, row)
             : (s_GyroButton[idx].kind != 0) ? inputEntryDown(joy, idx, &s_GyroButton[idx])
                                             : inputControlDown(joy, idx, PM_R);
    }
    s_GyroHoldDown[idx] = down;
}

/* Once per sim tick (portInputMouseTickConsume): take every slot's sum. A
 * slot whose gyro does not apply, or whose player is not live, drops it. */
void inputGyroTickConsume(void)
{
    extern s32 portPlayerControlsLive(s32 p);   /* bondview2.c; the poll may ask */
    static int noinput = -1;
    int slot;

    if (noinput < 0)
    {   /* GE_NOINPUT: stray real motion stays out of a harness run, as the pad merge's does */
        noinput = getenv("GE_NOINPUT") != NULL;
    }
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        float x, y;

        if (s_GyroSensor[slot] == 0)
        {
            s_GyroTickX[slot] = s_GyroTickY[slot] = 0.0f;
            continue;
        }
        SDL_LockSpinlock(&s_GyroLock[slot]);
        {   /* up to this tick's time: see TIME-ALIGNED RELEASE */
            Sint64 gap = (Sint64) SDL_GetTicksNS() - s_GyroLastNs[slot];
            float ax, ay;

            gap = (s_GyroLastNs[slot] == 0 || gap < 0) ? 0 : (gap > GYRO_HOLD_NS) ? GYRO_HOLD_NS : gap;
            ax = s_GyroRateX[slot] * (float) gap * 1.0e-9f;
            ay = s_GyroRateY[slot] * (float) gap * 1.0e-9f;
            x = s_GyroAccX[slot] + ax - s_GyroAheadX[slot];
            y = s_GyroAccY[slot] + ay - s_GyroAheadY[slot];
            s_GyroAheadX[slot] = ax;
            s_GyroAheadY[slot] = ay;
        }
        s_GyroAccX[slot] = s_GyroAccY[slot] = 0.0f;
        SDL_UnlockSpinlock(&s_GyroLock[slot]);
        if (noinput)
        {
            s_GyroHoldDown[slot] = 0;   /* the merge never refreshes it under noinput */
            s_GyroAimFed[slot] = 0;
        }
        if (noinput || !inputGyroLive(slot) || !portPlayerControlsLive(slot))
        {
            x = y = 0.0f;
            s_GyroAheadX[slot] = s_GyroAheadY[slot] = 0.0f;   /* nothing went out ahead */
        }
        s_GyroTickX[slot] = x * s_GyroSensX[slot];
        s_GyroTickY[slot] = y * s_GyroSensY[slot] * (s_GyroInvertY[slot] ? -1.0f : 1.0f);
    }
}

/* SCREENSHOT bind (any player's): the next presented frame of the main window
 * goes to Data/Screenshots/midas-YYYYMMDD-HHMMSS-mmm.bmp. The path is built
 * here on the main thread (portRootPath's buffer is shared) and handed to the
 * window manager, which writes it after the frame (gfx_sdl3.cpp). */
void inputScreenshotPollTick(void)
{
    extern const char *portRootPath(const char *name);       /* main.c */
    extern void gfx_shot_request_user(const char *path);     /* gfx_sdl3.cpp */
    char name[96];
    int pad;
    int hit = 0;

    for (pad = 0; pad < 4; pad++)
    {
        if (portJoyPortScreenshotTake(pad))
        {
            hit = 1;
        }
    }
    if (!hit)
    {
        return;
    }
    SDL_CreateDirectory(portRootPath("Data/Screenshots"));   /* fine when it exists */
    {
        SDL_Time now = 0;
        SDL_DateTime dt;

        SDL_GetCurrentTime(&now);
        if (!SDL_TimeToDateTime(now, &dt, true))
        {
            SDL_zero(dt);
        }
        SDL_snprintf(name, sizeof(name), "Data/Screenshots/midas-%04d%02d%02d-%02d%02d%02d-%03d.bmp",
                     dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second, dt.nanosecond / 1000000);
    }
    gfx_shot_request_user(portRootPath(name));
    portConLogf("ge: screenshot: %s\n", name);
}

/* From the poll (main thread): a finished calibration is logged and kept in
 * the pad's padN_gyro_bias (so its device record carries it), and a
 * gyro_recenter press starts one. */
void inputGyroPollTick(void)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    int slot;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (s_GyroSensor[slot] == 0)
        {
            continue;
        }
        if (s_GyroCalDone[slot])
        {
            char key[24], val[96];

            s_GyroCalDone[slot] = 0;
            SDL_snprintf(key, sizeof(key), "pad%d_gyro_bias", slot + 1);
            SDL_snprintf(val, sizeof(val), "%g,%g,%g",
                         (double) s_GyroBias[slot][0], (double) s_GyroBias[slot][1], (double) s_GyroBias[slot][2]);
            portVideoIniSetKey(key, val);
            portConLogf("ge: input: player %d gyro calibrated: bias %.2f %.2f %.2f deg/s\n", slot + 1,
                        (double) (s_GyroBias[slot][0] * GYRO_RAD2DEG), (double) (s_GyroBias[slot][1] * GYRO_RAD2DEG),
                        (double) (s_GyroBias[slot][2] * GYRO_RAD2DEG));
        }
        if (portJoyPortGyroRecenterTake(slot))
        {
            SDL_LockSpinlock(&s_GyroLock[slot]);
            inputGyroCalBegin(slot);
            SDL_UnlockSpinlock(&s_GyroLock[slot]);
            portConLogf("ge: input: player %d gyro recenter - hold the pad still a second\n", slot + 1);
        }
    }
}

/* The menu's integer view of padN_gyro* (portInputOptionGet / Set, the Gyro
 * page): gyro 0..3 (off / always / aim / hold), gyro_space 0..1 (yaw / local),
 * gyro_invert_y 0..1, and the sensitivities and deadzone as TENTHS. 1 = ours. */
int inputGyroOptionInt(int slot, const char *sub, s32 *get, const s32 *set)
{
    float *tenths = NULL;
    int *field = NULL;

    if (SDL_strcmp(sub, "gyro") == 0)                field = &s_GyroMode[slot];
    else if (SDL_strcmp(sub, "gyro_space") == 0)     field = &s_GyroSpace[slot];
    else if (SDL_strcmp(sub, "gyro_invert_y") == 0)  field = &s_GyroInvertY[slot];
    else if (SDL_strcmp(sub, "gyro_sens_x") == 0)    tenths = &s_GyroSensX[slot];
    else if (SDL_strcmp(sub, "gyro_sens_y") == 0)    tenths = &s_GyroSensY[slot];
    else if (SDL_strcmp(sub, "gyro_deadzone") == 0)  tenths = &s_GyroDeadzone[slot];
    else return 0;

    if (field != NULL)
    {
        if (get != NULL) *get = *field;
        if (set != NULL)
        {
            if (field == &s_GyroMode[slot])
            {
                *field = SDL_clamp(*set, GYRO_OFF, 3);
                if (s_InputInitDone)
                {
                    inputGyroApply(slot);   /* turns the sensor on or off now */
                }
            }
            else
            {
                *field = (field == &s_GyroSpace[slot]) ? SDL_clamp(*set, 0, 1) : (*set != 0);
            }
        }
        return 1;
    }
    if (get != NULL) *get = (s32) (*tenths * 10.0f + 0.5f);
    if (set != NULL) *tenths = (float) *set / 10.0f;
    return 1;
}

/* padN_gyro* from midas.ini / the device record (portInputSetOption); 1 = taken */
int inputGyroSetOption(int slot, const char *sub, const char *value)
{
    int i;

    if (SDL_strcmp(sub, "gyro") == 0)
    {
        int mode = -1;

        for (i = 0; i < 4; i++)
        {
            if (SDL_strcasecmp(value, sGyroModeNames[i]) == 0) mode = i;
        }
        if (mode < 0)
        {   /* 1 / on / true / yes also mean always, 0 / off / false / no off */
            if (SDL_strcasecmp(value, "on") == 0 || SDL_strcasecmp(value, "true") == 0 || SDL_strcasecmp(value, "yes") == 0)
            {
                mode = GYRO_ALWAYS;
            }
            else if (SDL_strcasecmp(value, "false") == 0 || SDL_strcasecmp(value, "no") == 0
                     || (value[0] >= '0' && value[0] <= '9') || value[0] == '-')
            {
                mode = (SDL_atoi(value) != 0) ? GYRO_ALWAYS : GYRO_OFF;
            }
            else
            {
                portConLogf("ge: input: pad%d_gyro=%s is not off / always / aim / hold - using off\n", slot + 1, value);
                mode = GYRO_OFF;
            }
        }
        s_GyroMode[slot] = mode;
        if (s_InputInitDone)
        {
            inputGyroApply(slot);   /* a live change (console set, record load) */
        }
        return 1;
    }
    if (SDL_strcmp(sub, "gyro_button") == 0)
    {
        SDL_strlcpy(s_GyroButtonTok[slot], value, sizeof(s_GyroButtonTok[slot]));
        s_GyroButton[slot].kind = 0;
        if (value[0] != '\0' && !inputParseMapToken(value, &s_GyroButton[slot]))
        {
            portConLogf("ge: input: pad%d_gyro_button=%s is not a pad token (bN / aN+ / hNu) - using the Aim row\n", slot + 1, value);
            s_GyroButton[slot].kind = 0;
        }
        return 1;
    }
    if (SDL_strcmp(sub, "gyro_sens_x") == 0)  { s_GyroSensX[slot] = (float) SDL_atof(value); return 1; }
    if (SDL_strcmp(sub, "gyro_sens_y") == 0)  { s_GyroSensY[slot] = (float) SDL_atof(value); return 1; }
    if (SDL_strcmp(sub, "gyro_invert_y") == 0) { s_GyroInvertY[slot] = SDL_atoi(value) != 0; return 1; }
    if (SDL_strcmp(sub, "gyro_deadzone") == 0) { s_GyroDeadzone[slot] = (float) SDL_atof(value); return 1; }
    if (SDL_strcmp(sub, "gyro_space") == 0)
    {
        s_GyroSpace[slot] = GYROSPACE_YAW;
        if (SDL_strcasecmp(value, "local") == 0)
        {
            s_GyroSpace[slot] = GYROSPACE_LOCAL;
        }
        else if (SDL_strcasecmp(value, "player") == 0)
        {
            portConLogf("ge: input: pad%d_gyro_space=player is not built yet (needs the accelerometer) - using yaw\n", slot + 1);
        }
        return 1;
    }
    if (SDL_strcmp(sub, "gyro_bias") == 0)
    {
        const char *p = value;

        SDL_LockSpinlock(&s_GyroLock[slot]);
        s_GyroBiasSet[slot] = 0;
        for (i = 0; i < 3; i++)
        {
            s_GyroBias[slot][i] = 0.0f;
        }
        for (i = 0; i < 3 && p != NULL && *p != '\0'; i++)
        {
            s_GyroBias[slot][i] = (float) SDL_atof(p);
            s_GyroBiasSet[slot] = 1;
            p = SDL_strchr(p, ',');
            if (p != NULL) p++;
        }
        SDL_UnlockSpinlock(&s_GyroLock[slot]);
        return 1;
    }
    return 0;
}

/* the record's spelling of each key (inputDevRecPadGet) */
void inputGyroOptionText(int slot, const char *sub, char *buf, int n)
{
    if (SDL_strcmp(sub, "gyro") == 0)            SDL_strlcpy(buf, sGyroModeNames[s_GyroMode[slot]], (size_t) n);
    else if (SDL_strcmp(sub, "gyro_button") == 0) SDL_strlcpy(buf, s_GyroButtonTok[slot], (size_t) n);
    else if (SDL_strcmp(sub, "gyro_sens_x") == 0) SDL_snprintf(buf, (size_t) n, "%g", (double) s_GyroSensX[slot]);
    else if (SDL_strcmp(sub, "gyro_sens_y") == 0) SDL_snprintf(buf, (size_t) n, "%g", (double) s_GyroSensY[slot]);
    else if (SDL_strcmp(sub, "gyro_invert_y") == 0) SDL_snprintf(buf, (size_t) n, "%d", s_GyroInvertY[slot]);
    else if (SDL_strcmp(sub, "gyro_deadzone") == 0) SDL_snprintf(buf, (size_t) n, "%g", (double) s_GyroDeadzone[slot]);
    else if (SDL_strcmp(sub, "gyro_space") == 0)  SDL_strlcpy(buf, sGyroSpaceNames[s_GyroSpace[slot]], (size_t) n);
    else if (SDL_strcmp(sub, "gyro_bias") == 0)
    {
        if (s_GyroBiasSet[slot])
        {
            SDL_snprintf(buf, (size_t) n, "%g,%g,%g", (double) s_GyroBias[slot][0], (double) s_GyroBias[slot][1],
                         (double) s_GyroBias[slot][2]);
        }
        else
        {
            buf[0] = '\0';
        }
    }
}

/**
 * This tick's gyro degrees for the pad in `slot` (player N = pad N), in the
 * mouse's units and sign (bondview2.c adds them to g_portMouseYawDeg /
 * g_portMousePitchDeg). 0 = no gyro applies on this slot now. *aimOnly = 1
 * says padN_gyro=aim: the caller adds them only while aiming.
 */
s32 portInputGyroLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg, s32 *aimOnly)
{
    if (dxdeg) *dxdeg = 0.0f;
    if (dydeg) *dydeg = 0.0f;
    if (aimOnly) *aimOnly = 0;
    if (slot < 0 || slot >= INPUT_MAX_PADS || !inputGyroLive(slot))
    {
        return 0;
    }
    if (dxdeg) *dxdeg = s_GyroTickX[slot];
    if (dydeg) *dydeg = s_GyroTickY[slot];
    if (aimOnly) *aimOnly = s_GyroMode[slot] == GYRO_AIM;
    return 1;
}

/**
 * 1 = the pad in `slot` is aiming with a direct device (a gyro that applies
 * now), so the player gets the mouse's Auto-Aim rule (video.c
 * portMouseBlocksAutoAim). The mouse itself is not counted here.
 */
s32 portInputSlotHasDirectAim(s32 slot)
{
    return slot >= 0 && slot < INPUT_MAX_PADS && inputGyroLive(slot)
        && (s_GyroMode[slot] != GYRO_AIM || s_GyroAimFed[slot]);
}

/**
 * bondview2.c portGyroAddDeg, on the player's tick: 1 = this tick's gyro
 * degrees went into the view, 0 = they were dropped (padN_gyro=aim outside
 * aim mode). Only then does the gyro take the player's Auto-Aim away.
 */
void portInputGyroAimFed(s32 slot, s32 fed)
{
    if (slot >= 0 && slot < INPUT_MAX_PADS)
    {
        s_GyroAimFed[slot] = fed != 0;
    }
}
