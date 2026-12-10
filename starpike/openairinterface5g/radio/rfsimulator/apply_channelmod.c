/*
 * Licensed to the OpenAirInterface (OAI) Software Alliance under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.
 * The OpenAirInterface Software Alliance licenses this file to You under
 * the OAI Public License, Version 1.1  (the "License"); you may not use this file
 * except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.openairinterface.org/?page_id=698
 *
 * Author and copyright: Laurent Thomas, open-cells.com
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *-------------------------------------------------------------------------------
 * For more information about the OpenAirInterface (OAI) Software Alliance:
 *      contact@openairinterface.org
 */

#include <complex.h>
#include <common/utils/LOG/log.h>
#include <openair1/SIMULATION/TOOLS/sim.h>
#include "openair2/LAYER2/NR_MAC_gNB/mac_config.h"
#include "rfsimulator.h"


// NOTE(bxhu): Linearly interpolate satellite orbit trace at time t_sec.
// @param cd      channel descriptor holding the pre-loaded trace arrays
// @param t_sec   simulation time in seconds
// @param px,py,pz  [out] interpolated satellite position in ECEF (meters)
// @param vx,vy,vz  [out] interpolated satellite velocity in ECEF (meters/second)
static void interp_sat_trace(const channel_desc_t *cd, double t_sec,
                              double *px, double *py, double *pz,
                              double *vx, double *vy, double *vz)
{
  const int n = cd->sat_trace_len;
  const double *tt = cd->sat_trace_time;

  // Clamp to trace bounds
  if (t_sec <= tt[0]) {
    *px = cd->sat_trace_pos_x[0]; *py = cd->sat_trace_pos_y[0]; *pz = cd->sat_trace_pos_z[0];
    *vx = cd->sat_trace_vel_x[0]; *vy = cd->sat_trace_vel_y[0]; *vz = cd->sat_trace_vel_z[0];
    return;
  }
  if (t_sec >= tt[n - 1]) {
    *px = cd->sat_trace_pos_x[n-1]; *py = cd->sat_trace_pos_y[n-1]; *pz = cd->sat_trace_pos_z[n-1];
    *vx = cd->sat_trace_vel_x[n-1]; *vy = cd->sat_trace_vel_y[n-1]; *vz = cd->sat_trace_vel_z[n-1];
    return;
  }

  // Forward scan from cached index (monotonic time → O(1) amortized)
  int idx = ((channel_desc_t *)cd)->sat_trace_last_idx;
  if (idx >= n - 1) idx = 0;
  while (idx < n - 2 && tt[idx + 1] < t_sec) idx++;
  while (idx > 0 && tt[idx] > t_sec) idx--;
  ((channel_desc_t *)cd)->sat_trace_last_idx = idx;

  const double frac = cd->sat_interp_zoh ? 0.0
      : (t_sec - tt[idx]) / (tt[idx + 1] - tt[idx]);
  #define LERP(arr) ((arr)[idx] + frac * ((arr)[idx + 1] - (arr)[idx]))
  *px = LERP(cd->sat_trace_pos_x); *py = LERP(cd->sat_trace_pos_y); *pz = LERP(cd->sat_trace_pos_z);
  *vx = LERP(cd->sat_trace_vel_x); *vy = LERP(cd->sat_trace_vel_y); *vz = LERP(cd->sat_trace_vel_z);
  #undef LERP
}

// NOTE(bxhu): Numeric differentiation
// Compute (distance, velocity-of-distance, acceleration-of-distance) between a ground point
// and the satellite using numerical differentiation at t, t+5, t+10.
// Works with both trace-driven and built-in circular orbit.
static void compute_link_dynamics(const channel_desc_t *cd, double t,
                                  double gnd_x, double gnd_y, double gnd_z,
                                  double sat_x, double sat_y, double sat_z,
                                  double *out_dist, double *out_vel, double *out_acc)
{
  double pos_sat_x5, pos_sat_y5, pos_sat_z5;
  double pos_sat_x10, pos_sat_y10, pos_sat_z10;

  if (cd->sat_trace_file != NULL) {
    // trace-driven mode
    double vdummy_x, vdummy_y, vdummy_z;
    interp_sat_trace(cd, t + 5,
                     &pos_sat_x5, &pos_sat_y5, &pos_sat_z5,
                     &vdummy_x, &vdummy_y, &vdummy_z);
    interp_sat_trace(cd, t + 10,
                     &pos_sat_x10, &pos_sat_y10, &pos_sat_z10,
                     &vdummy_x, &vdummy_y, &vdummy_z);
  } else {
    // oai built-in static mode
    const double radius_earth = 6377900;
    const double radius_sat = radius_earth + cd->sat_height;
    const double GM_earth = 3.986e14;
    const double w_sat = sqrt(GM_earth / (radius_sat * radius_sat * radius_sat));
    const double t5 = t + 5;
    const double t10 = t + 10;
    pos_sat_x5  = 0;
    pos_sat_y5  = radius_sat * sin(w_sat * t5);
    pos_sat_z5  = radius_sat * cos(w_sat * t5);
    pos_sat_x10 = 0;
    pos_sat_y10 = radius_sat * sin(w_sat * t10);
    pos_sat_z10 = radius_sat * cos(w_sat * t10);
  }

  // Distance at t
  const double dx0 = gnd_x - sat_x;
  const double dy0 = gnd_y - sat_y;
  const double dz0 = gnd_z - sat_z;
  const double d0  = sqrt(dx0 * dx0 + dy0 * dy0 + dz0 * dz0);

  // Distance at t+5
  const double dx5 = gnd_x - pos_sat_x5;
  const double dy5 = gnd_y - pos_sat_y5;
  const double dz5 = gnd_z - pos_sat_z5;
  const double d5  = sqrt(dx5 * dx5 + dy5 * dy5 + dz5 * dz5);

  // Distance at t+10
  const double dx10 = gnd_x - pos_sat_x10;
  const double dy10 = gnd_y - pos_sat_y10;
  const double dz10 = gnd_z - pos_sat_z10;
  const double d10  = sqrt(dx10 * dx10 + dy10 * dy10 + dz10 * dz10);

  *out_dist = d0;
  *out_vel  = 2 * (d5 - d0) / 5 - (d10 - d0) / 10;
  *out_acc  = (d10 - d0) / 50 - (d5 - d0) / 25;
  if (*out_acc < 0)
    *out_acc = 0;
}

void update_channel_model(channel_desc_t *channelDesc, int nbSamples, uint64_t TS)
{
  // NTN mode: contains built-in and our extension
  if ((channelDesc->sat_height > 0)
      && (channelDesc->enable_dynamic_delay
          || channelDesc->enable_dynamic_Doppler))
  {
    double pos_sat_x, pos_sat_y, pos_sat_z;
    double vel_sat_x, vel_sat_y, vel_sat_z;
    double pos_ue_x, pos_ue_y, pos_ue_z;
    double pos_gnb_x, pos_gnb_y, pos_gnb_z;
    double t; // simulation time in seconds

    // NOTE(bxhu): Set Sat/UE position based on mode
    if (channelDesc->sat_trace_file != NULL) {
      // --- Trace-driven mode ---
      t = (TS - channelDesc->start_TS) / channelDesc->sampling_rate;
      
      // (1) fetch sat position/velocity from conf
      // NOBUG: interp_sat_trace() has a "hidden" side effect:
      interp_sat_trace(channelDesc, t,
                       &pos_sat_x, &pos_sat_y, &pos_sat_z,
                       &vel_sat_x, &vel_sat_y, &vel_sat_z);
      
      // (2) fetch UE position from conf
      pos_ue_x = channelDesc->pos_ue_x;
      pos_ue_y = channelDesc->pos_ue_y;
      pos_ue_z = channelDesc->pos_ue_z;
    } else {
      // --- Built-in circular orbit model ---
      const double radius_earth = 6377900; // m
      const double radius_sat = radius_earth + channelDesc->sat_height;
      const double GM_earth = 3.986e14; // m^3/s^2
      const double w_sat = sqrt(GM_earth / (radius_sat * radius_sat * radius_sat)); // rad/s

      const double start_phase = -acos(radius_earth / radius_sat);
      const double end_phase = -start_phase;
      const double start_time = start_phase / w_sat;
      const double end_time = end_phase / w_sat;
      const uint64_t duration_samples = (end_time - start_time) * channelDesc->sampling_rate;
      t = start_time + ((TS - channelDesc->start_TS) % duration_samples) / channelDesc->sampling_rate;

      // (1) built-in sat position/velocity mode
      pos_sat_x = 0;
      pos_sat_y = radius_sat * sin(w_sat * t);
      pos_sat_z = radius_sat * cos(w_sat * t);
      vel_sat_x = 0;
      vel_sat_y = w_sat * radius_sat * cos(w_sat * t);
      vel_sat_z = -w_sat * radius_sat * sin(w_sat * t);

      // (2) fetch UE position from conf
      pos_ue_x = channelDesc->pos_ue_x;
      pos_ue_y = channelDesc->pos_ue_y;
      pos_ue_z = channelDesc->pos_ue_z;
    }

    // NOTE(bxhu): Set gNB position based on mode
    if (channelDesc->modelid == SAT_LEO_REGEN) {
      // Regenerative: gNB IS the satellite (from trace)
      pos_gnb_x = pos_sat_x;
      pos_gnb_y = pos_sat_y;
      pos_gnb_z = pos_sat_z;
    } else {
      // Transparent: gNB is a ground station (from config)
      pos_gnb_x = channelDesc->pos_gnb_x;
      pos_gnb_y = channelDesc->pos_gnb_y;
      pos_gnb_z = channelDesc->pos_gnb_z;
    }

    const double c = (double) SPEED_OF_LIGHT;
    const double f_c = channelDesc->center_freq;

    // NOTE(bxhu): Update all parameters for UPLINK and DOWNLINK
    if (channelDesc->is_uplink) // UE -> SAT -> gNB (UPLINK)
    {
      // UE -> SAT access link
      const double dir_ue_sat_x = pos_sat_x - pos_ue_x;
      const double dir_ue_sat_y = pos_sat_y - pos_ue_y;
      const double dir_ue_sat_z = pos_sat_z - pos_ue_z;

      const double dist_ue_sat = sqrt(dir_ue_sat_x * dir_ue_sat_x + dir_ue_sat_y * dir_ue_sat_y + dir_ue_sat_z * dir_ue_sat_z);
      const double vel_ue_sat = (vel_sat_x * dir_ue_sat_x + vel_sat_y * dir_ue_sat_y + vel_sat_z * dir_ue_sat_z) / dist_ue_sat;
      const double f_doppler_ue_sat = (-vel_ue_sat / c) * f_c;

      // Init SAT -> gNB feeder link (transparent mode only, regenerative mode = 0)
      double dist_sat_gnb = 0;
      double vel_sat_gnb = 0;
      double acc_sat_gnb = 0;
      double f_doppler_sat_gnb = 0;
      double sib19_dist, sib19_vel, sib19_acc; // SIB19 link dynamics (mode-dependent)

      if (channelDesc->modelid == SAT_LEO_TRANS) {
        // TRANS: SIB19 uses feeder link dynamics (SAT-gNB)
        // Feeder link: SAT -> gNB
        const double dir_sat_gnb_x = pos_gnb_x - pos_sat_x;
        const double dir_sat_gnb_y = pos_gnb_y - pos_sat_y;
        const double dir_sat_gnb_z = pos_gnb_z - pos_sat_z;
        dist_sat_gnb = sqrt(dir_sat_gnb_x * dir_sat_gnb_x + dir_sat_gnb_y * dir_sat_gnb_y + dir_sat_gnb_z * dir_sat_gnb_z);

        // Feeder link radial velocity (analytical)
        vel_sat_gnb = -(vel_sat_x * dir_sat_gnb_x + vel_sat_y * dir_sat_gnb_y + vel_sat_z * dir_sat_gnb_z) / dist_sat_gnb;
        f_doppler_sat_gnb = (-vel_sat_gnb / c) * f_c;

        compute_link_dynamics(channelDesc, t, pos_gnb_x, pos_gnb_y, pos_gnb_z,
                              pos_sat_x, pos_sat_y, pos_sat_z,
                              &sib19_dist, &sib19_vel, &sib19_acc);
      } else {
        // REGEN: gNB IS the satellite – no feeder link.
        // The UE already computes the full access-link round-trip via
        // ephemeris (N_UE_TA_adj in nr_ntn_l1.c line#123), so SIB19 must not
        // duplicate the access-link delay/drift/accel.
        sib19_dist = 0;
        sib19_vel  = 0;
        sib19_acc  = 0;
      }

      // Total propagation delay
      const double prop_delay = (dist_ue_sat + dist_sat_gnb) / c;
      if (channelDesc->enable_dynamic_delay)
        channelDesc->channel_offset = prop_delay * channelDesc->sampling_rate;

      // Total Doppler: both legs for TRANS, single leg for REGEN
      const double f_doppler_total = f_doppler_ue_sat + f_doppler_sat_gnb;
      if (channelDesc->enable_dynamic_Doppler)
        channelDesc->Doppler_phase_inc = 2 * M_PI * f_doppler_total / channelDesc->sampling_rate;

      if (TS / (unsigned int)channelDesc->sampling_rate != (TS + nbSamples) / (unsigned int)channelDesc->sampling_rate) {
        LOG_I(HW,
              "Satellite orbit: time %f s, Position = (%f, %f, %f), Velocity = (%f, %f, %f)\n",
              t, pos_sat_x, pos_sat_y, pos_sat_z, vel_sat_x, vel_sat_y, vel_sat_z);
        LOG_I(HW, "Uplink delay %f ms, Doppler UE->SAT %f kHz, SAT->gNB %f kHz, total %f kHz\n",
              prop_delay * 1000, f_doppler_ue_sat / 1000, f_doppler_sat_gnb / 1000, f_doppler_total / 1000);
      }

      const int samples_per_subframe = channelDesc->sampling_rate / 1000;
      const int abs_subframe = TS / samples_per_subframe;
      // update SIB19 information for the next frame
      if (abs_subframe % 10 == 0) {
        gnb_sat_position_update_t sat_position = {
            .sfn = (abs_subframe / 10 + 1) % 1024,
            .subframe = 0,
            .delay = 2 * sib19_dist / (c * 4.072e-9),
            .drift = 2 * sib19_vel / (c * 0.2e-9),
            .accel = 2 * sib19_acc / (c * 0.2e-10),
            .position.X = pos_sat_x / 1.3,
            .position.Y = pos_sat_y / 1.3,
            .position.Z = pos_sat_z / 1.3,
            .velocity.X = vel_sat_x / 0.06,
            .velocity.Y = vel_sat_y / 0.06,
            .velocity.Z = vel_sat_z / 0.06,
        };
        // Here we update the SIB19 information directly in the gNB MAC layer.
        // Without rf-simulator, in a real system or with an external channel emulator, the SIB19 updates would
        // be provided via an external interface (e.g. O-RAN E2 interface) to the MAC layer (in the O-DU).
        // We do it directly here, because we can, and an E2 Interface implementation (e.g using FlexRIC)
        // would pull too many dependencies into rf-simulator, just for updating SIB19.
        nr_update_sib19(&sat_position);
      }
    }
    else // gNB -> SAT -> UE (DOWNLINK)
    { 
      // SAT -> UE access link
      const double dir_sat_ue_x = pos_ue_x - pos_sat_x;
      const double dir_sat_ue_y = pos_ue_y - pos_sat_y;
      const double dir_sat_ue_z = pos_ue_z - pos_sat_z;

      const double dist_sat_ue = sqrt(dir_sat_ue_x * dir_sat_ue_x + dir_sat_ue_y * dir_sat_ue_y + dir_sat_ue_z * dir_sat_ue_z);
      const double vel_sat_ue = (vel_sat_x * dir_sat_ue_x + vel_sat_y * dir_sat_ue_y + vel_sat_z * dir_sat_ue_z) / dist_sat_ue;
      const double f_doppler_sat_ue = (vel_sat_ue / (c - vel_sat_ue)) * f_c;

      // Init gNB -> SAT feeder link (transparent mode only, regenerative mode = 0)
      double dist_gnb_sat = 0;
      double f_doppler_gnb_sat = 0;

      if (channelDesc->modelid == SAT_LEO_TRANS) {
        const double dir_gnb_sat_x = pos_sat_x - pos_gnb_x;
        const double dir_gnb_sat_y = pos_sat_y - pos_gnb_y;
        const double dir_gnb_sat_z = pos_sat_z - pos_gnb_z;
        dist_gnb_sat = sqrt(dir_gnb_sat_x * dir_gnb_sat_x + dir_gnb_sat_y * dir_gnb_sat_y + dir_gnb_sat_z * dir_gnb_sat_z);

        // Feeder link radial velocity (analytical)
        const double vel_gnb_sat = (vel_sat_x * dir_gnb_sat_x + vel_sat_y * dir_gnb_sat_y + vel_sat_z * dir_gnb_sat_z) / dist_gnb_sat;
        f_doppler_gnb_sat = (-vel_gnb_sat / c) * f_c;
      }

      // Total propagation delay
      const double prop_delay = (dist_gnb_sat + dist_sat_ue) / c;
      if (channelDesc->enable_dynamic_delay)
        channelDesc->channel_offset = prop_delay * channelDesc->sampling_rate;

      // Total Doppler: both legs for TRANS, single leg for REGEN
      const double f_doppler_total = f_doppler_gnb_sat + f_doppler_sat_ue;
      if (channelDesc->enable_dynamic_Doppler)
        channelDesc->Doppler_phase_inc = 2 * M_PI * f_doppler_total / channelDesc->sampling_rate;

      if (TS / (unsigned int)channelDesc->sampling_rate != (TS + nbSamples) / (unsigned int)channelDesc->sampling_rate) {
        LOG_I(HW,
              "Satellite orbit: time %f s, Position = (%f, %f, %f), Velocity = (%f, %f, %f)\n",
              t, pos_sat_x, pos_sat_y, pos_sat_z, vel_sat_x, vel_sat_y, vel_sat_z);
        LOG_I(HW, "Downlink delay %f ms, Doppler gNB->SAT %f kHz, SAT->UE %f kHz, total %f kHz\n",
              prop_delay * 1000, f_doppler_gnb_sat / 1000, f_doppler_sat_ue / 1000, f_doppler_total / 1000);
      }
    }
  }
}

/*
  Legacy study:
  The parameters are:
  gain&loss (decay, signal power, ...)
  either a fixed gain in dB, a target power in dBm or ACG (automatic control gain) to a target average
  => don't redo the AGC, as it was used in UE case, that must have a AGC inside the UE
  will be better to handle the "set_gain()" called by UE to apply it's gain (enable test of UE power loop)
  lin_amp = pow(10.0,.05*txpwr_dBm)/sqrt(nb_tx_antennas);
  a lot of operations in legacy, grouped in one simulation signal decay: txgain*decay*rxgain

  multi_path (auto convolution, ISI, ...)
  either we regenerate the channel (call again random_channel(desc,0)), or we keep it over subframes
  legacy: we regenerate each sub frame in UL, and each frame only in DL
*/
void rxAddInput(c16_t **input_sig,
                cf_t *after_channel_sig,
                int rxAnt,
                channel_desc_t *channelDesc,
                int nbSamples,
                uint64_t TS)
{
  // channelDesc->path_loss_dB should contain the total path gain
  // so, in actual RF: tx gain + path loss + rx gain (+antenna gain, ...)
  // UE and NB gain control to be added
  // Fixme: not sure when it is "volts" so dB is 20*log10(...) or "power", so dB is 10*log10(...)
  const double pathLossLinear = pow(10, channelDesc->path_loss_dB / 20.0);
  // Energy in one sample to calibrate input noise
  // the normalized OAI value seems to be 256 as average amplitude (numerical amplification = 1)
  const double noise_per_sample = pow(10, channelDesc->noise_power_dB / 10.0) * 256;
  const int nbTx = channelDesc->nb_tx;
  double Doppler_phase_cur = channelDesc->Doppler_phase_cur[rxAnt];
  Doppler_phase_cur -= 2 * M_PI * round(Doppler_phase_cur / (2 * M_PI));

  for (int i = 0; i < nbSamples; i++) {
    cf_t *out_ptr = after_channel_sig + i;
    struct complexd rx_tmp = {0};

    for (int txAnt = 0; txAnt < nbTx; txAnt++) {
      const struct complexd *channelModel = channelDesc->ch[rxAnt + (txAnt * channelDesc->nb_rx)];

      // const struct complex *channelModelEnd=channelModel+channelDesc->channel_length;
      for (int l = 0; l < (int)channelDesc->channel_length; l++) {
        const int idx = i - l + channelDesc->channel_length - 1;
        const struct complex16 tx16 = input_sig[txAnt][idx];
        rx_tmp.r += tx16.r * channelModel[l].r - tx16.i * channelModel[l].i;
        rx_tmp.i += tx16.i * channelModel[l].r + tx16.r * channelModel[l].i;
      } // l
    }

    if (channelDesc->Doppler_phase_inc != 0.0) {
#ifdef CMPLX
      double complex in = CMPLX(rx_tmp.r, rx_tmp.i);
#else
      double complex in = rx_tmp.r + rx_tmp.i * I;
#endif
      double complex out = in * cexp(Doppler_phase_cur * I);
      rx_tmp.r = creal(out);
      rx_tmp.i = cimag(out);
      Doppler_phase_cur += channelDesc->Doppler_phase_inc;
    }

    out_ptr->r += rx_tmp.r * pathLossLinear + noise_per_sample * gaussZiggurat(0.0, 1.0);
    out_ptr->i += rx_tmp.i * pathLossLinear + noise_per_sample * gaussZiggurat(0.0, 1.0);
    out_ptr++;
  }

  channelDesc->Doppler_phase_cur[rxAnt] = Doppler_phase_cur;

  // Cast to a wrong type for compatibility !
  LOG_D(HW,
        "Input power %f, output power: %f, channel path loss %f, noise coeff: %f \n",
        10 * log10((double)signal_energy((int32_t *)&input_sig[0], nbSamples)),
        10 * log10((double)signal_energy((int32_t *)after_channel_sig, nbSamples)),
        channelDesc->path_loss_dB,
        10 * log10(noise_per_sample));
}
