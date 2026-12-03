/* Deterministic synthesis: mechanical transients and tonal motor/robot cues.
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0 */
#include "effects.h"
#include <math.h>
#include <string.h>
void audio_effects_init(struct audio_effects *m)
{
    memset(m,0,sizeof(*m));const unsigned duration[]={10080,4800,2400,14400,14400,8640,19200,7200,19200,19200,
        2400,14400,19200,12000,9600,19200,18432,
        /* Fleet (17-26): key, invitation, your turn, aim, gun, splash, hit, sunk, won, lost. */
        1680,19200,16800,1200,13440,19200,19200,19200,19200,19200};
    for(unsigned k=0;k<AUDIO_EFFECT_KINDS;k++){
        m->length[k]=duration[k];uint32_t seed=0x52454c41u+k*117;
        double lp=0;
        for(unsigned i=0;i<duration[k];i++){
            seed=seed*1664525u+1013904223u;double noise=((int)(seed>>16)-32768)/32768.0,t=i/48000.0;
            double env=1-(double)i/duration[k],v=0;
            if(k==0)v=(noise*.42+sin(6.283185307*(135*t-90*t*t))*.5)*exp(-t*27);
            if(k==1)v=(noise*.35+sin(t*6.283185307*940)*.55)*exp(-t*55);
            if(k==2)v=(noise*.45+sin(t*6.283185307*1200)*.3)*exp(-t*160);
            if(k==3)v=noise*env*((i%4800)<380?.75:.015)+sin(t*6.283185307*220)*exp(-t*45)*.2;
            if(k==4)v=(sin(6.283185307*(300*t+650*t*t))*.4+sin(t*6.283185307*75)*.15)*env;
            if(k==5)v=(sin(t*6.283185307*155)*.55+noise*.35)*exp(-t*18);
            if(k==6)v=(sin(t*6.283185307*79)*.45+sin(t*6.283185307*158)*.15+noise*.08)*env;
            if(k==7)v=sin(t*6.283185307*(i<3600?523.25:783.99))*env*.45;
            if(k==8)v=(noise*.68+sin(6.283185307*(65*t-25*t*t))*.55)*exp(-t*14);
            if(k==9){double click=(i%8400)/48000.0;v=(noise*.65+sin(click*6.283185307*430)*.25)*exp(-click*90)*env;}
            if(k==10)v=(noise*.52+sin(t*6.283185307*125)*.35)*exp(-t*110);
            if(k==11)v=(noise*.4+sin(6.283185307*(180*t+550*t*t))*.23)*env*env;
            if(k==12)v=(noise*.6+sin(6.283185307*(68*t-42*t*t))*.55)*exp(-t*12);
            if(k==13){double f=i<4000?659.25:i<8000?830.61:1318.51;v=sin(t*6.283185307*f)*env*env*.34;}
            if(k==14)v=(sin(6.283185307*(960*t-900*t*t))*.34+noise*.1)*env*env;
            /* A soft rotor thrum and an original four-note minor arpeggio.
             * Their low gain leaves room for the combat transients. */
            if(k==15)v=(sin(t*6.283185307*62)*.09+noise*.04)*(.35+.65*pow(.5+.5*sin(t*6.283185307*26),4))*sin(3.141592653589793*i/duration[k]);
            if(k==16){static const double note[]={164.81,196.00,246.94,293.66};double local=(i%4608)/48000.0;v=(sin(t*6.283185307*note[i/4608])*.12+sin(t*6.283185307*note[i/4608]*2)*.03)*exp(-local*28)*env;}
            /* Fleet's sonar room: pings for people, weight for guns, water
             * as low-passed noise. Quiet beside the combat games' bank. */
            if(k==17)v=(sin(t*6.283185307*1480)*.30+noise*.10)*exp(-t*150);
            if(k==18){double u=i<8400?t:t-.175;v=(sin(u*6.283185307*(i<8400?988:1319))*.36+sin(u*6.283185307*(i<8400?1976:2637))*.08)*exp(-u*13)*(env<.2?env*5:1);}
            if(k==19){double u=i<7200?t:t-.15;v=sin(u*6.283185307*1175)*(i<7200?.40:.13)*exp(-u*16)*(env<.2?env*5:1);}
            if(k==20)v=sin(t*6.283185307*1860)*.22*exp(-t*190);
            if(k==21)v=(noise*.50*exp(-t*38)+sin(6.283185307*(120*t-150*t*t))*.55*exp(-t*17))*(env<.15?env/.15:1);
            if(k==22){lp+=(noise-lp)*.10;double sw=t<.05?t/.05:exp(-(t-.05)*10);v=(lp*1.55+noise*.07)*sw*(env<.2?env*5:1);}
            if(k==23){lp+=(noise-lp)*.30;v=(lp*.62*exp(-t*13)+sin(6.283185307*(96*t-80*t*t))*.42*exp(-t*9)+sin(t*6.283185307*587)*.10*exp(-t*26))*(env<.2?env*5:1);}
            if(k==24){lp+=(noise-lp)*.05;v=(sin(6.283185307*(170*t-150*t*t))*.42+lp*1.3+sin(t*6.283185307*(700+900*t))*.06*(sin(t*6.283185307*17)>0))*sin(3.141592653589793*i/duration[k]);}
            if(k==25){static const double n3[]={523.25,659.25,783.99,1046.50};unsigned q=i/4800;double u=(i%4800)/48000.0;v=(sin(t*6.283185307*n3[q])*.30+sin(t*6.283185307*n3[q]*2)*.07)*(q==3?exp(-u*7):exp(-u*14))*(env<.15?env/.15:1);}
            if(k==26){static const double n4[]={392.00,311.13,233.08,155.56};unsigned q=i/4800;double u=(i%4800)/48000.0;v=(sin(t*6.283185307*n4[q])*.32+sin(t*6.283185307*n4[q]*.5)*.12)*exp(-u*(q==3?6:11))*(env<.15?env/.15:1);}
            double attack=i<96?i/96.0:1;m->bank[k][i]=(int16_t)(v*attack*6500);
        }
    }
}
void audio_effects_play(struct audio_effects *m,unsigned kind)
{
    if(!m||kind>=AUDIO_EFFECT_KINDS)return;
    int free=-1;for(int i=0;i<4;i++)if(!m->voice[i].active){free=i;break;}
    if(free<0){if(kind==0||kind==2||kind==8||kind==10||kind==11||kind==12||kind==14)free=3;else{m->dropped++;return;}}
    m->voice[free].active=true;m->voice[free].kind=kind;m->voice[free].at=0;m->played++;
}
void audio_effects_mix(struct audio_effects *m,int16_t *out,size_t frames)
{
    if(frames>960)frames=960;
    for(size_t j=0;j<frames;j++){
        int sum=0;for(int i=0;i<4;i++)if(m->voice[i].active){unsigned k=m->voice[i].kind;sum+=m->bank[k][m->voice[i].at++];if(m->voice[i].at>=m->length[k])m->voice[i].active=false;}
        out[j]=(int16_t)(sum>8192?8192:sum< -8192?-8192:sum);
    }
}
