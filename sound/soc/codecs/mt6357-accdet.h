/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2019 MediaTek Inc.
 * MT6357 PMIC ACCDET 3.5mm headset jack detection driver header.
 */

#ifndef _MT6357_ACCDET_H_
#define _MT6357_ACCDET_H_

#include <sound/soc.h>

#if IS_ENABLED(CONFIG_SND_SOC_MT6357_ACCDET)
int mt6357_accdet_enable_jack_detect(struct snd_soc_component *comp,
				     struct snd_soc_jack *jack);
#else
static inline int mt6357_accdet_enable_jack_detect(struct snd_soc_component *comp,
						   struct snd_soc_jack *jack)
{
	return -ENODEV;
}
#endif

#endif /* _MT6357_ACCDET_H_ */
