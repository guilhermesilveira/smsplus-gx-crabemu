/* SMS Plus GX performance fork, 2026-12-22. Render pending audio up to writes and frame boundaries. */
/* SMS Plus GX performance fork, 2026-12-22. Use the CrabEmu PSG and preserve its state when reinitializing sound. */
/******************************************************************************
 *  Sega Master System / GameGear Emulator
 *  Copyright (C) 1998-2007  Charles MacDonald
 *
 *  additionnal code by Eke-Eke (SMS Plus GX)
 *
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 *   Sound emulation.
 *
 ******************************************************************************/
/*
 * See git commit history for more information.
 * - Gameblabla
 * July 16th 2019 : Remove extra if condition.
 * June 6th 2019 : Correctly set the PSG parameters for SG-1000 and Colecovision.
 * March 13th 2019 : Partial revert due to CrabZ80. The switching to C99 datatypes had been done again.
 * March 7th 2019 : Minor changes to sound.c. (Some trimming down, more switching to C99 datatypes and more.
 * February 2nd 2019 : Change the names of some sound functions.
 * October 12th 2019 : Switching some variables in functions to c99 datatypes.
*/
#include "shared.h"
#include "config.h"

snd_t snd;
static int16_t **fm_buffer;
static int16_t **psg_buffer;
static int32_t *smptab;
static int32_t smptab_len;
static int32_t samples_due;

sn76489_t psg_sn;


uint32_t SMSPLUS_sound_init(void)
{
	static uint8_t *fmbuf = NULL;
	sn76489_t saved_psg;
	int32_t restore_sound = 0;
	int32_t i;

	snd.fm_which = option.fm;
	snd.fps = (sms.display == DISPLAY_NTSC) ? FPS_NTSC : FPS_PAL;
	snd.fm_clock = (sms.display == DISPLAY_NTSC) ? CLOCK_NTSC : CLOCK_PAL;
	snd.psg_clock = (sms.display == DISPLAY_NTSC) ? CLOCK_NTSC : CLOCK_PAL;
	snd.sample_rate = SOUND_FREQUENCY;
	snd.mixer_callback = NULL;

	/* Save register settings */
	if(snd.enabled)
	{
		restore_sound = 1;
		memcpy(&saved_psg, &psg_sn, sizeof(saved_psg));
		fmbuf = malloc(FM_GetContextSize());
		if (!fmbuf) return 0;
		FM_GetContext(fmbuf);

		/* If we are reinitializing, shut down sound emulation */
		SMSPLUS_sound_shutdown();
	}

	/* Disable sound until initialization is complete */
	snd.enabled = 0;

	/* Check if sample rate is invalid */
	if(snd.sample_rate < 8000 || snd.sample_rate > 48000)
		return 0;

	/* Assign stream mixing callback if none provided */
	if(!snd.mixer_callback)
		snd.mixer_callback = SMSPLUS_sound_mixer_callback;

	/* Calculate number of samples generated per frame */
	snd.sample_count = (snd.sample_rate / snd.fps);

	/* Calculate size of sample buffer */
	snd.buffer_size = snd.sample_count * 2;

	/* Free sample buffer position table if previously allocated */
	if(smptab)
	{
		free(smptab);
		smptab = NULL;
	}

	/* Prepare incremental info */
	snd.done_so_far = samples_due = 0;
	smptab_len = (sms.display == DISPLAY_NTSC) ? 262 : 313;
	smptab = malloc(smptab_len * sizeof(int32_t));

	if(!smptab)
	{
		printf("Failed to malloc smptab\n");
		return 0;
	}

	for (i = 0; i < smptab_len; i++)
	{
		float calc = (snd.sample_count * i);
		calc = calc / (float)smptab_len;
		smptab[i] = (int32_t)calc;
	}

	/* Allocate emulated sound streams */
	for(i = 0; i < STREAM_MAX; i++)
	{
		snd.stream[i] = malloc(snd.buffer_size);
		if(!snd.stream[i]) return 0;
		memset(snd.stream[i], 0, snd.buffer_size);
	}

	/* Allocate sound output streams */
	snd.output = malloc(snd.buffer_size*2);

	if(!snd.output)
		return 0;

	/* Set up buffer pointers */
	fm_buffer = (int16_t **)&snd.stream[STREAM_FM_MO];
	psg_buffer = (int16_t **)&snd.stream[STREAM_PSG_L];

	/* Set up SN76489 emulation */
	sn76489_init(&psg_sn, (float)snd.psg_clock, (float)snd.sample_rate,
	(sms.console < CONSOLE_SMS) ? SN76489_NOISE_BITS_SG1000 : SN76489_NOISE_BITS_SMS,
	(sms.console < CONSOLE_SMS) ? SN76489_NOISE_TAPPED_SG1000 : SN76489_NOISE_TAPPED_SMS);

	/* Set up YM2413 emulation */
	FM_Init();

	/* Restore YM2413 register settings */
	if(restore_sound)
	{
		memcpy(&psg_sn, &saved_psg, sizeof(psg_sn));
		FM_SetContext(fmbuf);
		free(fmbuf);
	}

	/* Inform other functions that we can use sound */
	snd.enabled = 1;

	return 1;
}


void SMSPLUS_sound_shutdown(void)
{
	uint32_t i;

	if(!snd.enabled)
		return;

	/* Free emulated sound streams */
	for(i = 0; i < STREAM_MAX; i++)
	{
		if(snd.stream[i])
		{
			free(snd.stream[i]);
			snd.stream[i] = NULL;
		}
	}

	/* Free sound output buffers */
	if(snd.output)
	{
		free(snd.output);
		snd.output = NULL;
	}

	/* Free sample buffer position table if previously allocated */
	if (smptab)
	{
		free(smptab);
		smptab = NULL;
	}

	/* Shut down YM2413 emulation */
	FM_Shutdown();
}


void SMSPLUS_sound_reset(void)
{
	if(!snd.enabled)
		return;

	/* Reset SN76489 emulator */
	sn76489_reset(&psg_sn, (float)snd.psg_clock, (float)snd.sample_rate,
	(sms.console < CONSOLE_SMS) ? SN76489_NOISE_BITS_SG1000 : SN76489_NOISE_BITS_SMS,
	(sms.console < CONSOLE_SMS) ? SN76489_NOISE_TAPPED_SG1000 : SN76489_NOISE_TAPPED_SMS);

	/* Reset YM2413 emulator */
	FM_Reset();
}


/* Writes affect the samples of their own scanline. Finish the
 * preceding lines before a register changes, or at frame end. */
static void flush_audio(void)
{
	int32_t offset = snd.done_so_far;
	int32_t n = samples_due - offset;
	if (n <= 0)
		return;

	int16_t *psg[2] = {psg_buffer[0] + offset, psg_buffer[1] + offset};
	int16_t *fm[2] = {fm_buffer[0] + offset, fm_buffer[1] + offset};
	sn76489_execute_samples(&psg_sn, psg[0], psg[1], n);
	FM_Update(fm, n);
	snd.done_so_far = samples_due;
}

void SMSPLUS_sound_update(int32_t line)
{
	if (line != smptab_len - 1)
	{
		samples_due = smptab[line];
		return;
	}
	samples_due = snd.sample_count;
	flush_audio();
	snd.mixer_callback(snd.output, snd.sample_count);
	snd.done_so_far = samples_due = 0;
}

/* Generic FM+PSG stereo mixer callback */
void SMSPLUS_sound_mixer_callback(int16_t *output, int32_t length)
{
	int32_t i;
	for(i = 0; i < length; i++)
	{
		int16_t temp = (fm_buffer[0][i] + fm_buffer[1][i]) / 2;
		output[i * 2] = (temp + psg_buffer[0][i]) * option.soundlevel;
		output[i * 2 + 1] = (temp + psg_buffer[1][i]) * option.soundlevel;
	}
}

/*--------------------------------------------------------------------------*/
/* Sound chip access handlers                                               */
/*--------------------------------------------------------------------------*/

void psg_stereo_w(int32_t data)
{
	flush_audio();
	/*if(!snd.enabled) return;*/
	sn76489_set_output_channels(&psg_sn, data);
}


void psg_write(int32_t data)
{
	flush_audio();
	/*if(!snd.enabled) return;*/
	sn76489_write(&psg_sn, data);
}

/*--------------------------------------------------------------------------*/
/* Mark III FM Unit / Master System (J) built-in FM handlers                */
/*--------------------------------------------------------------------------*/

uint32_t fmunit_detect_r(void)
{
	return sms.fm_detect;
}

void fmunit_detect_w(uint32_t data)
{
	if(/* !snd.enabled || */ !sms.use_fm) return;
	sms.fm_detect = data;
}

void fmunit_write(uint32_t offset, uint8_t data)
{
	if(/* !snd.enabled || */ !sms.use_fm) return;
	flush_audio();
	FM_Write(offset, data);
}
