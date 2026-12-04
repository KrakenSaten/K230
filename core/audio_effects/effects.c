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
        1680,19200,16800,1200,13440,19200,19200,19200,19200,19200,
        /* Radar (27-36): start, select, lock, hit, foul, lost, level, critical, record, over. */
        15360,1440,5760,12480,13440,10560,14400,13440,19200,19200,
        /* Clock's alerts (37-42): chime low and high, beep, pulse, wood low and high. */
        19200,19200,4320,13440,12000,12000};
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
            /* Radar's tube: square-ish electronic tones, short and dry, so a
             * busy scope is a rhythm rather than a wash. sq() is a sine pushed
             * towards a square by its own third and fifth. */
#define SQ(f) (sin(t*6.283185307*(f))+sin(t*6.283185307*(f)*3)*.28+sin(t*6.283185307*(f)*5)*.12)
            if(k==27){static const double n5[]={329.63,493.88,659.25,987.77};unsigned q=i/3840;double u=(i%3840)/48000.0;v=SQ(n5[q])*.20*exp(-u*(q==3?9:22))*(env<.12?env/.12:1);}
            if(k==28)v=SQ(1245)*.16*exp(-t*170);
            if(k==29){double u=i<2400?t:t-.05;v=SQ(i<2400?1568:2093)*.19*exp(-u*38)*(env<.2?env*5:1);}
            if(k==30){lp+=(noise-lp)*.45;v=(SQ(880-2600*t*(t<.12?1:0))*.20*exp(-t*20)+lp*.55*exp(-t*26)+sin(6.283185307*(140*t-180*t*t))*.30*exp(-t*14))*(env<.15?env/.15:1);}
            if(k==31){double w=sin(t*6.283185307*31)>0?1:.35;v=(SQ(196)*.20+SQ(207.65)*.16)*w*exp(-t*9)*(env<.15?env/.15:1);}
            if(k==32)v=SQ(440-900*t)*.17*exp(-t*11)*(env<.2?env*5:1);
            if(k==33){static const double n6[]={523.25,659.25,783.99};unsigned q=i/4800;double u=(i%4800)/48000.0;v=SQ(n6[q])*.18*exp(-u*(q==2?10:20))*(env<.12?env/.12:1);}
            if(k==34){double u=(i%6720)/48000.0;v=SQ(622.25)*.20*exp(-u*24)*(env<.1?env*10:1);}
            if(k==35){static const double n7[]={523.25,659.25,783.99,1046.50,1318.51};unsigned q=i/3840;double u=(i%3840)/48000.0;v=(SQ(n7[q])*.17+sin(t*6.283185307*n7[q]*2)*.05)*exp(-u*(q==4?7:18))*(env<.1?env*10:1);}
            if(k==36){static const double n8[]={392.00,329.63,261.63,196.00};unsigned q=i/4800;double u=(i%4800)/48000.0;v=SQ(n8[q])*.19*exp(-u*(q==3?6:13))*(env<.12?env/.12:1);}
#undef SQ
            /* Clock's alerts: single notes an alarm repeats in a pattern. A
             * struck bar for the chime - a fundamental under two inharmonic
             * partials that die sooner - a dry quartz beep, a soft swelling
             * pulse, and a wooden bar with a short ring. Sized to be heard
             * across a room at the platform's own ceiling, no louder than
             * the games' cues: the mixer's limit is the same for all. */
            if(k==37||k==38){double f=k==37?659.25:880.00;v=(sin(t*6.283185307*f)*.42*exp(-t*7)+sin(t*6.283185307*f*2.76)*.14*exp(-t*16)+sin(t*6.283185307*f*5.40)*.06*exp(-t*30))*(env<.12?env/.12:1);}
            if(k==39)v=(sin(t*6.283185307*2093)*.34+sin(t*6.283185307*4186)*.07)*(t<.004?t/.004:1)*(env<.25?env*4:1);
            if(k==40){double sw=sin(3.141592653589793*i/duration[k]);v=(sin(t*6.283185307*440)*.40+sin(t*6.283185307*880)*.12)*sw*sw;}
            if(k==41||k==42){double f=k==41?523.25:783.99;v=(sin(t*6.283185307*f)*.44*exp(-t*13)+sin(t*6.283185307*f*4)*.10*exp(-t*42))*(env<.15?env/.15:1);}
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
