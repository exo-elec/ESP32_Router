/*==================================================================================================
 * Project      : EFR32_Zigbee & EFR32_HOST (shared canonical wire codec)
 * Layer        : 00_common
 * File         : 00_common/sync_proto.h
 * Version      : 2.0
 *
 * Brief description:
 * Zero-heap strict C89 CRC-16/CCITT-FALSE binary sync protocol (0xCA 0x5E magic,
 * 32-byte SPI full-duplex frames + UART framing) shared between EFR32_Zigbee,
 * EFR32_HOST, and IWR1843 linkage bridges.
 *
 * Wire frame layout (32 bytes fixed for SPI full-duplex and UART framed packets):
 *   [0]      0xCA (MAGIC0)
 *   [1]      0x5E (MAGIC1)
 *   [2]      version (EFR32_SYNC_PROTO_VER = 2)
 *   [3]      msg_type (efr32_sync_msg_t)
 *   [4]      seq (monotonic uint8 sequence number)
 *   [5]      payload_len (0..24)
 *   [6..29]  payload (24 bytes, zero-padded beyond payload_len)
 *   [30..31] CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over bytes [0..29], LE
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EFR32_SYNC_PROTO_H
#define EFR32_SYNC_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EFR32_SYNC_MAGIC0           0xCAu
#define EFR32_SYNC_MAGIC1           0x5Eu
#define EFR32_SYNC_PROTO_VER        2u
#define EFR32_SYNC_FRAME_BYTES      32u
#define EFR32_SYNC_HEADER_BYTES     6u
#define EFR32_SYNC_MAX_PAYLOAD      24u
#define EFR32_SYNC_CRC_BYTES        2u

/* Message types */
#define EFR32_SYNC_MSG_VITALS       0x01u
#define EFR32_SYNC_MSG_EPOCH30      0x02u
#define EFR32_SYNC_MSG_PARAMS_CHUNK 0x03u
#define EFR32_SYNC_MSG_ZIGBEE_STAT  0x04u
#define EFR32_SYNC_MSG_IWR_PHASE    0x05u
#define EFR32_SYNC_MSG_ENTER_BLT    0x06u

/* Sleep / cabin vital state codes (matches ZCL EP4 Multistate Input 0x0012) */
#define VITAL_STATE_UNKNOWN         0u
#define VITAL_STATE_AWAKE           1u
#define VITAL_STATE_RESTLESS        2u
#define VITAL_STATE_LIGHT           3u
#define VITAL_STATE_DEEP            4u
#define VITAL_STATE_REM             5u
#define VITAL_STATE_COUNT           6u

/* Vitals frame flags */
#define EFR32_VITALS_FLAG_OCCUPIED      0x01u
#define EFR32_VITALS_FLAG_HR_VALID      0x02u
#define EFR32_VITALS_FLAG_RR_VALID      0x04u
#define EFR32_VITALS_FLAG_MOTION_GATE   0x08u
#define EFR32_VITALS_FLAG_AI_CLASSIFIER 0x10u
#define EFR32_VITALS_FLAG_FALL_ALERT    0x20u  /* 2nd-gen 4D confirmed fall alert */
#define EFR32_VITALS_FLAG_BED_EXIT      0x40u  /* 2nd-gen 4D LYING->SITTING/STANDING pulse */
#define EFR32_VITALS_FLAG_FAN_3D_VETO   0x80u  /* 2nd-gen 3D ceiling/blade fan track vetoed */

/* Zigbee status flags */
#define EFR32_ZB_FLAG_JOINED        0x01u
#define EFR32_ZB_FLAG_STEERING      0x02u
#define EFR32_ZB_FLAG_BLE_CONN      0x04u
#define EFR32_ZB_FLAG_BLE_OTA_BUSY  0x08u
#define EFR32_ZB_FLAG_PARAMS_VALID  0x10u
#define EFR32_ZB_FLAG_IWR_LINK_OK   0x20u

/* Bootloader enter cookie (prevents accidental reboot from noise) */
#define EFR32_ENTER_BLT_COOKIE      0xB107u
#define EFR32_BLT_MODE_UART_DFU     1u
#define EFR32_BLT_MODE_BLE_INSTALL  2u

/* Modality validity bits (Dataset Schema v1 parity with C2000; bits 5..6 carry 2-bit 4D posture) */
#define MODALITY_BIT_RADAR_PHASE    0x01u
#define MODALITY_BIT_THERMAL_32X24  0x02u
#define MODALITY_BIT_AHT20          0x04u
#define MODALITY_BIT_MIC_I2S        0x08u
#define MODALITY_BIT_PIR            0x10u
#define EFR32_MODALITY_POSTURE_SHIFT 5u
#define EFR32_MODALITY_POSTURE_MASK  0x60u  /* 0=unknown, 1=lying, 2=sitting, 3=standing */

typedef struct {
    uint16_t hr_bpm_x10;        /* Heart rate in 0.1 BPM (0 = unknown) */
    uint16_t rr_rpm_x10;        /* Respiration rate in 0.1 RPM (0 = unknown) */
    uint8_t  signal_quality;    /* 0..100 percent */
    uint8_t  flags;             /* EFR32_VITALS_FLAG_* */
    uint8_t  vital_state;       /* VITAL_STATE_* (0..5) */
    uint8_t  state_confidence;  /* 0..100 percent */
    int16_t  ddisp_um_x10;      /* Physical chest delta displacement in 0.1 um */
    int16_t  snr_db_x10;        /* Radar target SNR in 0.1 dB */
    uint16_t range_bin;         /* Tracked chest range bin */
    uint16_t target_range_cm;   /* Target range in cm */
    uint8_t  branch_id;         /* 1=car, 2=air */
    uint8_t  modality_mask;     /* MODALITY_BIT_* */
    uint32_t timestamp_ms;      /* Monotonic ms timestamp */
} efr32_vitals_payload_t;

typedef struct {
    uint32_t epoch_index;       /* 30 s epoch counter */
    uint16_t hr_med_x10;        /* 30 s median HR (0.1 BPM) */
    uint16_t rr_med_x10;        /* 30 s median RR (0.1 RPM) */
    uint16_t hr_spread_x10;     /* 30 s HR IQR/spread (0.1 BPM) */
    uint16_t rr_cv_x100;        /* 30 s RR coeff of variation (0.01) */
    uint16_t motion_um;         /* 30 s RMS micro-motion displacement (um) */
    uint16_t breath_depth_um;   /* 30 s median breath depth (um) */
    uint8_t  stillness_pct;     /* 0..100 percent stillness */
    uint8_t  kept_pct;          /* 0..100 percent valid frames */
    uint8_t  vital_state;       /* VITAL_STATE_* (0..5) */
    uint8_t  state_confidence;  /* 0..100 percent */
    uint8_t  modality_mask;     /* MODALITY_BIT_* */
    uint8_t  flags;             /* Bit 0: occupied, Bit 1: reliable, Bit 2: ai_used */
} efr32_epoch30_payload_t;

typedef struct {
    uint16_t offset;            /* Byte offset inside serialized vital_params_t */
    uint16_t total_len;         /* Total serialized byte length */
    uint8_t  chunk_len;         /* 0..18 data bytes in this chunk */
    uint8_t  flags;             /* Bit 0: commit on final chunk, Bit 1: read_req */
    uint8_t  data[18];          /* Chunk payload bytes */
} efr32_params_chunk_t;

typedef struct {
    uint8_t  flags;             /* EFR32_ZB_FLAG_* */
    uint8_t  channel;           /* 802.15.4 channel (11..26, 0=none) */
    uint16_t pan_id;            /* Zigbee PAN ID */
    uint16_t node_id;           /* Zigbee short node ID */
    uint8_t  branch_id;         /* Active firmware branch (1=car, 2=air) */
    uint8_t  ota_progress_pct;  /* 0..100 during BLE OTA */
    uint32_t params_crc32;      /* CRC-32 of active vital_params_t */
    uint32_t rx_frames;         /* Count of valid sync frames received */
    uint16_t rx_crc_errors;     /* Count of CRC failures */
    uint16_t fw_version_packed; /* (major<<8) | minor */
} efr32_zigbee_status_t;

typedef struct {
    uint32_t frame_id;          /* Radar frame counter */
    uint16_t range_bin;         /* Selected chest range bin */
    uint16_t target_range_cm;   /* Range in cm */
    int16_t  dphase_mrad;       /* Raw delta phase in milliradians */
    int16_t  ddisp_um_x10;      /* Wavelength-normalized displacement in 0.1 um */
    int16_t  snr_db_x10;        /* Target SNR in 0.1 dB */
    uint32_t carrier_mhz;       /* Carrier frequency in MHz (e.g. 79000) */
    uint8_t  flags;             /* Bit 0: valid, Bit 1: motion_spike */
    uint8_t  branch_id;         /* 1=car, 2=air */
} efr32_iwr_phase_t;

typedef struct {
    uint16_t cookie;            /* Must equal EFR32_ENTER_BLT_COOKIE */
    uint8_t  mode;              /* EFR32_BLT_MODE_* */
    uint8_t  reserved;
} efr32_enter_blt_t;

typedef struct {
    uint8_t msg_type;
    uint8_t seq;
    uint8_t payload_len;
    uint8_t payload[EFR32_SYNC_MAX_PAYLOAD];
} efr32_sync_frame_t;

typedef struct {
    uint8_t buf[EFR32_SYNC_FRAME_BYTES];
    uint8_t pos;
    uint32_t frames_ok;
    uint32_t crc_errors;
} efr32_sync_parser_t;

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
uint16_t efr32_sync_crc16(const uint8_t *data, size_t len);

/* Low-level frame encode / decode */
int efr32_sync_encode_raw(uint8_t out[EFR32_SYNC_FRAME_BYTES],
                          uint8_t msg_type,
                          uint8_t seq,
                          const uint8_t *payload,
                          uint8_t payload_len);

int efr32_sync_decode_raw(const uint8_t in[EFR32_SYNC_FRAME_BYTES],
                          efr32_sync_frame_t *out);

/* Streaming byte-by-byte parser (for UART RX ring buffers) */
void efr32_sync_parser_init(efr32_sync_parser_t *p);
int  efr32_sync_parser_feed(efr32_sync_parser_t *p, uint8_t byte, efr32_sync_frame_t *out);

/* Typed payload codecs (strict little-endian wire packing) */
int efr32_sync_pack_vitals(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                           const efr32_vitals_payload_t *v);
int efr32_sync_unpack_vitals(const efr32_sync_frame_t *f, efr32_vitals_payload_t *v);

int efr32_sync_pack_epoch30(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                            const efr32_epoch30_payload_t *e);
int efr32_sync_unpack_epoch30(const efr32_sync_frame_t *f, efr32_epoch30_payload_t *e);

int efr32_sync_pack_params_chunk(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                                 const efr32_params_chunk_t *c);
int efr32_sync_unpack_params_chunk(const efr32_sync_frame_t *f, efr32_params_chunk_t *c);

int efr32_sync_pack_zigbee_status(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                                  const efr32_zigbee_status_t *s);
int efr32_sync_unpack_zigbee_status(const efr32_sync_frame_t *f, efr32_zigbee_status_t *s);

int efr32_sync_pack_iwr_phase(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                              const efr32_iwr_phase_t *ph);
int efr32_sync_unpack_iwr_phase(const efr32_sync_frame_t *f, efr32_iwr_phase_t *ph);

int efr32_sync_pack_enter_blt(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                              const efr32_enter_blt_t *req);
int efr32_sync_unpack_enter_blt(const efr32_sync_frame_t *f, efr32_enter_blt_t *req);

/* Physical displacement helper: um = dphase_mrad * um_per_rad_x100 / 100000 */
int16_t efr32_dphase_mrad_to_ddisp_um_x10(int16_t dphase_mrad, uint16_t um_per_rad_x100);

#ifdef __cplusplus
}
#endif

#endif /* EFR32_SYNC_PROTO_H */
