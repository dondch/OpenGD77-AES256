#ifndef DCDM_EXPERIMENT_H
#define DCDM_EXPERIMENT_H
#include <stdint.h>
typedef enum { DCDM_EXP_OFF = 0, DCDM_EXP_LEADER = 1, DCDM_EXP_MS = 2 } dcdm_exp_mode_t;
/* Hardware timeslot interrupt instrumentation; not yet a DCDM phase lock. */
extern volatile uint32_t dcdmExperimentSlotIrqCount;
extern volatile uint32_t dcdmExperimentLeaderSlotIrqCount;
extern volatile uint32_t dcdmExperimentMsSlotIrqCount;
extern volatile uint8_t dcdmExperimentLastCachTimecode;
extern volatile uint8_t dcdmExperimentLastSyncType;
extern volatile uint32_t dcdmExperimentTxCsbkCount;
extern volatile uint32_t dcdmExperimentRxCsbkCount;
extern volatile uint8_t dcdmExperimentLastRxCsbk[12];
dcdm_exp_mode_t dcdmExperimentGetMode(void);
void dcdmExperimentSetMode(dcdm_exp_mode_t mode);
void dcdmExperimentResetCounters(void);
#endif
