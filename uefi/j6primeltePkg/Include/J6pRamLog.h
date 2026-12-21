#ifndef _J6P_RAM_LOG_H_
#define _J6P_RAM_LOG_H_

#include <Base.h>

#define J6P_LOG_BUFFER_BASE      0xA9500000ULL
#define J6P_LOG_BUFFER_SIZE      0x00040000U
#define J6P_LOG_MAGIC            SIGNATURE_32 ('J', 'L', 'O', 'G')
#define J6P_LOG_VERSION          1U

#define J6P_FB_NEW_BASE          0xA9000000U
#define J6P_FB_NEW_SIZE          0x00500000U
#define J6P_FB_ABOOT_BASE        0xA8000000U
#define J6P_FB_ABOOT_SIZE        0x00400000U

typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT32 Capacity;
  UINT32 WritePos;
  UINT32 FlushedPos;
  UINT32 Wrapped;
  // MDP5 pre-switch diagnostics captured in SEC before reprogramming SSPP
  UINT32 MdpMatched;
  UINT32 MdpPipeIdx;
  UINT32 MdpOldSrcAddr;
  UINT32 MdpOldSrcSize;
  UINT32 MdpOldStride;
  UINT32 MdpOldFormat;
  UINT32 MdpOldUnpack;
  UINT32 MdpNewSrcAddr;
  UINT32 MdpNewStride;
  UINT32 Reserved[1];
  UINT8  Data[];
} J6P_RAM_LOG_HEADER;

#endif /* _J6P_RAM_LOG_H_ */
