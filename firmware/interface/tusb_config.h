#pragma once
// TinyUSB: one serial port and one sound card (Specification §6 and §7).
#define CFG_TUSB_RHPORT0_MODE OPT_MODE_DEVICE
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_CDC 1
#define CFG_TUD_CDC_RX_BUFSIZE 1024
#define CFG_TUD_CDC_TX_BUFSIZE 2048
#define CFG_TUD_CDC_EP_BUFSIZE 64

// 48 samples of 2 bytes in each frame of 1 ms, and room for one more.
#define SOUND_PACKET 98
#define CFG_TUD_AUDIO 1
#define CFG_TUD_AUDIO_FUNC_1_DESC_LEN SOUND_DESCRIPTOR_LENGTH
#define CFG_TUD_AUDIO_FUNC_1_N_AS_INT 2
#define CFG_TUD_AUDIO_FUNC_1_CTRL_BUF_SZ 64
#define CFG_TUD_AUDIO_ENABLE_EP_IN 1
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX SOUND_PACKET
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ (2 * SOUND_PACKET)
#define CFG_TUD_AUDIO_EP_IN_FLOW_CONTROL 0   // each packet is written just before it goes, always 48 samples
#define CFG_TUD_AUDIO_ENABLE_EP_OUT 1
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX SOUND_PACKET
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ (2 * SOUND_PACKET)

// The sound card's descriptors: the control interface with the clock and both ways, then one
// interface each way, whose setting 0 is silent and 1 has the samples.
#define SOUND_WAY_LENGTH (2 * TUD_AUDIO_DESC_STD_AS_INT_LEN + TUD_AUDIO_DESC_CS_AS_INT_LEN \
    + TUD_AUDIO_DESC_TYPE_I_FORMAT_LEN + TUD_AUDIO_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO_DESC_CS_AS_ISO_EP_LEN)
#define SOUND_ENTITIES_LENGTH (TUD_AUDIO_DESC_CLK_SRC_LEN \
    + 2 * (TUD_AUDIO_DESC_INPUT_TERM_LEN + TUD_AUDIO_DESC_OUTPUT_TERM_LEN))
#define SOUND_DESCRIPTOR_LENGTH (TUD_AUDIO_DESC_IAD_LEN + TUD_AUDIO_DESC_STD_AC_LEN + TUD_AUDIO_DESC_CS_AC_LEN \
    + SOUND_ENTITIES_LENGTH + 2 * SOUND_WAY_LENGTH)
