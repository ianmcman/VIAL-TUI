/* kb-macro.c — VIA macro & keymap TUI for DOIO KB16-01
 * Build: gcc -o kb-macro kb-macro.c -lhidapi-hidraw -lncurses
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <locale.h>
#include <unistd.h>
#include <sys/wait.h>
#include <time.h>
#include <hidapi/hidapi.h>
#include <ncurses.h>

/* ── Hardware ──────────────────────────────────────────────────────────── */
#define VID            0xd010
#define PID            0x1601
#define VIA_USAGE_PAGE 0xFF60
#define VIA_USAGE      0x61
#define KB_ROWS        4
#define KB_COLS        5

/* ── VIA commands ─────────────────────────────────────────────────────── */
#define CMD_KC_GET      0x04
#define CMD_KC_SET      0x05
#define CMD_MACRO_COUNT 0x0C
#define CMD_MACRO_SIZE  0x0D
#define CMD_MACRO_GET   0x0E
#define CMD_MACRO_SET   0x0F
#define CMD_LAYER_COUNT 0x11
#define CMD_KMAP_GET    0x12
/* CMD_ENC_GET/SET (0x14/0x15) not used — this keyboard uses ENCODER_MAP_ENABLE,
 * which stores encoder CW/CCW at virtual rows KB_ROWS+encoder_idx via CMD_KC_GET/SET */

/* ── VIAL protocol ────────────────────────────────────────────────────── */
#define VIAL_PREFIX       0xFE
#define VIAL_GET_ENCODER  0x03
#define VIAL_SET_ENCODER  0x04
#define VIAL_UNLOCK_START 0x06
#define VIAL_UNLOCK_POLL  0x07
#define VIAL_LOCK         0x08

/* ── Macro wire format ────────────────────────────────────────────────── */
#define SS_PREFIX 0x01
#define SS_TAP    0x01
#define SS_DOWN   0x02
#define SS_UP     0x03
#define SS_DELAY  0x04

/* ── Limits ───────────────────────────────────────────────────────────── */
#define MAX_MACROS   64
#define MAX_ACTIONS  256
#define MAX_KEY_LEN  32
#define MAX_TEXT_LEN 512
#define MAX_LAYERS   16
#define MAX_BUF      16384

/* ── Color pairs ──────────────────────────────────────────────────────── */
#define CP_TITLE    1
#define CP_SEL      2
#define CP_DIRTY    3
#define CP_LAYER_KC 4
#define CP_MACRO_KC 5
#define CP_FKEY     6
#define CP_FKEY_BG  7
#define CP_DOWN     8
#define CP_UP       9
#define CP_DELAY    10

/* ── KC8 table ────────────────────────────────────────────────────────── */
typedef struct { uint16_t code; const char *name; } KCEntry;

static const KCEntry KC8_TBL[] = {
    {0x04,"KC_A"}, {0x05,"KC_B"}, {0x06,"KC_C"}, {0x07,"KC_D"},
    {0x08,"KC_E"}, {0x09,"KC_F"}, {0x0A,"KC_G"}, {0x0B,"KC_H"},
    {0x0C,"KC_I"}, {0x0D,"KC_J"}, {0x0E,"KC_K"}, {0x0F,"KC_L"},
    {0x10,"KC_M"}, {0x11,"KC_N"}, {0x12,"KC_O"}, {0x13,"KC_P"},
    {0x14,"KC_Q"}, {0x15,"KC_R"}, {0x16,"KC_S"}, {0x17,"KC_T"},
    {0x18,"KC_U"}, {0x19,"KC_V"}, {0x1A,"KC_W"}, {0x1B,"KC_X"},
    {0x1C,"KC_Y"}, {0x1D,"KC_Z"},
    {0x1E,"KC_1"}, {0x1F,"KC_2"}, {0x20,"KC_3"}, {0x21,"KC_4"},
    {0x22,"KC_5"}, {0x23,"KC_6"}, {0x24,"KC_7"}, {0x25,"KC_8"},
    {0x26,"KC_9"}, {0x27,"KC_0"},
    {0x28,"KC_ENTER"},{0x29,"KC_ESC"}, {0x2A,"KC_BSPC"},{0x2B,"KC_TAB"},
    {0x2C,"KC_SPC"}, {0x2D,"KC_MINS"},{0x2E,"KC_EQL"}, {0x2F,"KC_LBRC"},
    {0x30,"KC_RBRC"},{0x31,"KC_BSLS"},{0x33,"KC_SCLN"},{0x34,"KC_QUOT"},
    {0x35,"KC_GRV"}, {0x36,"KC_COMM"},{0x37,"KC_DOT"}, {0x38,"KC_SLSH"},
    {0x39,"KC_CAPS"},
    {0x3A,"KC_F1"}, {0x3B,"KC_F2"}, {0x3C,"KC_F3"}, {0x3D,"KC_F4"},
    {0x3E,"KC_F5"}, {0x3F,"KC_F6"}, {0x40,"KC_F7"}, {0x41,"KC_F8"},
    {0x42,"KC_F9"}, {0x43,"KC_F10"},{0x44,"KC_F11"},{0x45,"KC_F12"},
    {0x49,"KC_INS"}, {0x4A,"KC_HOME"},{0x4B,"KC_PGUP"},
    {0x4C,"KC_DEL"}, {0x4D,"KC_END"}, {0x4E,"KC_PGDN"},
    {0x4F,"KC_RGHT"},{0x50,"KC_LEFT"},{0x51,"KC_DOWN"},{0x52,"KC_UP"},
    {0xE0,"KC_LCTL"},{0xE1,"KC_LSFT"},{0xE2,"KC_LALT"},{0xE3,"KC_LGUI"},
    {0xE4,"KC_RCTL"},{0xE5,"KC_RSFT"},{0xE6,"KC_RALT"},{0xE7,"KC_RGUI"},
};
#define KC8_SIZE ((int)(sizeof KC8_TBL / sizeof KC8_TBL[0]))

static const KCEntry KC16_EXTRA[] = {
    {0x0000,"KC_NO"}, {0x0001,"KC_TRNS"},
    {0x0046,"KC_PSCR"},{0x0047,"KC_SCRL"},{0x0048,"KC_PAUS"},
    {0x0065,"KC_APP"},
    {0x00A8,"KC_MUTE"},{0x00A9,"KC_VOLU"},{0x00AA,"KC_VOLD"},
    {0x00AB,"KC_MNXT"},{0x00AC,"KC_MPRV"},{0x00AD,"KC_MSTP"},{0x00AE,"KC_MPLY"},
    {0x00AF,"KC_MSEL"},{0x00B0,"KC_EJCT"},
    {0x00B1,"KC_MAIL"},{0x00B2,"KC_CALC"},{0x00B3,"KC_MYCM"},
    {0x00B4,"KC_WSCH"},{0x00B5,"KC_WHOM"},{0x00B6,"KC_WBAK"},{0x00B7,"KC_WFWD"},
    {0x00B8,"KC_WSTP"},{0x00B9,"KC_WREF"},{0x00BA,"KC_WFAV"},
    {0x00BB,"KC_MFFD"},{0x00BC,"KC_MRWD"},
    /* mouse keycodes */
    {0x00CD,"MS_UP"},  {0x00CE,"MS_DOWN"},{0x00CF,"MS_LEFT"},{0x00D0,"MS_RGHT"},
    {0x00D1,"MS_BTN1"},{0x00D2,"MS_BTN2"},{0x00D3,"MS_BTN3"},
    {0x00D4,"MS_BTN4"},{0x00D5,"MS_BTN5"},{0x00D6,"MS_BTN6"},
    {0x00D7,"MS_BTN7"},{0x00D8,"MS_BTN8"},
    {0x00D9,"MS_WHLU"},{0x00DA,"MS_WHLD"},{0x00DB,"MS_WHLL"},{0x00DC,"MS_WHLR"},
    {0x00DD,"MS_ACL0"},{0x00DE,"MS_ACL1"},{0x00DF,"MS_ACL2"},
};
#define KC16_EXTRA_SIZE ((int)(sizeof KC16_EXTRA / sizeof KC16_EXTRA[0]))

static const char *kc8_name(uint8_t code) {
    for (int i = 0; i < KC8_SIZE; i++)
        if ((uint8_t)KC8_TBL[i].code == code) return KC8_TBL[i].name;
    return NULL;
}

static int kc8_code(const char *name) {
    char upper[MAX_KEY_LEN];
    int j = 0;
    while (name[j] && j < MAX_KEY_LEN-1) {
        upper[j] = (char)toupper((unsigned char)name[j]); j++;
    }
    upper[j] = '\0';
    for (int i = 0; i < KC8_SIZE; i++)
        if (strcmp(KC8_TBL[i].name, upper) == 0) return (int)KC8_TBL[i].code;
    return -1;
}

static void kc16_name(uint16_t kc, char *out, int outsz) {
    for (int i = 0; i < KC16_EXTRA_SIZE; i++)
        if (KC16_EXTRA[i].code == kc) { snprintf(out,outsz,"%s",KC16_EXTRA[i].name); return; }
    for (int i = 0; i < KC8_SIZE; i++)
        if (KC8_TBL[i].code == kc) { snprintf(out,outsz,"%s",KC8_TBL[i].name); return; }
    if (kc>=0x5100&&kc<=0x51FF){snprintf(out,outsz,"MO(%d)",kc&0xFF);return;}
    if (kc>=0x5200&&kc<=0x52FF){snprintf(out,outsz,"TG(%d)",kc&0xFF);return;}
    if (kc>=0x5300&&kc<=0x53FF){snprintf(out,outsz,"DF(%d)",kc&0xFF);return;}
    if (kc>=0x5700&&kc<=0x57FF){snprintf(out,outsz,"TO(%d)",kc&0xFF);return;}
    if (kc>=0x5C00&&kc<=0x5CFF){snprintf(out,outsz,"OSL(%d)",kc&0xFF);return;}
    if (kc>=0x7700&&kc<=0x77FF){snprintf(out,outsz,"M%d",kc&0xFF);return;}
    if (kc>=0x0100&&kc<=0x0FFF) {
        int m = (kc>>8)&0x0F;
        char mods[64]="";
        if (m&1) strcat(mods,"LCTL+");
        if (m&2) strcat(mods,"LSFT+");
        if (m&4) strcat(mods,"LALT+");
        if (m&8) strcat(mods,"LGUI+");
        int ml = (int)strlen(mods);
        if (ml>0 && mods[ml-1]=='+') mods[ml-1]='\0';
        char base[32];
        const char *bn = kc8_name(kc&0xFF);
        if (bn) snprintf(base,sizeof base,"%s",bn);
        else    snprintf(base,sizeof base,"0x%02X",kc&0xFF);
        snprintf(out,outsz,"%s(%.*s)",mods,outsz-4>0?outsz-4:1,base);
        return;
    }
    snprintf(out,outsz,"0x%04X",kc);
}

static int parse_kc16(const char *name) {
    char s[64]; int j=0;
    while (name[j]&&j<63){s[j]=(char)toupper((unsigned char)name[j]);j++;}
    s[j]='\0';
    char *p=s; while(*p==' ')p++;
    char *end=p+(int)strlen(p)-1;
    while(end>p&&(*end==' '||*end=='\r'||*end=='\n'))*end--='\0';

    for (int i=0;i<KC16_EXTRA_SIZE;i++)
        if(strcmp(KC16_EXTRA[i].name,p)==0) return KC16_EXTRA[i].code;
    for (int i=0;i<KC8_SIZE;i++)
        if(strcmp(KC8_TBL[i].name,p)==0) return KC8_TBL[i].code;
    if(strcmp(p,"TRNS")==0||strcmp(p,"TRANSPARENT")==0) return 0x0001;
    if(strcmp(p,"NO")==0||strcmp(p,"NONE")==0) return 0x0000;

    static const struct{const char*pfx;int base;} lp[]={
        {"MO(",0x5100},{"TG(",0x5200},{"DF(",0x5300},{"TO(",0x5700},{"OSL(",0x5C00}
    };
    for (int i=0;i<5;i++) {
        int pl=(int)strlen(lp[i].pfx);
        if(strncmp(p,lp[i].pfx,pl)==0) return lp[i].base|(atoi(p+pl)&0xFF);
    }
    if(p[0]=='M'&&isdigit((unsigned char)p[1])) return 0x7700|(atoi(p+1)&0xFF);
    if(p[0]=='0'&&p[1]=='X') return (int)strtol(p,NULL,16);

    /* modifier combo: LCTL+LSFT(KC_T) */
    char *lpar=strchr(p,'(');
    char *rpar=lpar?strrchr(p,')'):NULL;
    if(lpar&&rpar&&rpar>lpar){
        char modstr[64]; int mlen=(int)(lpar-p);
        if(mlen<64){
            memcpy(modstr,p,mlen); modstr[mlen]='\0';
            char base[32]; int blen=(int)(rpar-lpar-1);
            if(blen<32){
                memcpy(base,lpar+1,blen); base[blen]='\0';
                int bits=0;
                if(strstr(modstr,"LCTL"))bits|=1;
                if(strstr(modstr,"LSFT"))bits|=2;
                if(strstr(modstr,"LALT"))bits|=4;
                if(strstr(modstr,"LGUI"))bits|=8;
                if(bits){
                    int bkc=parse_kc16(base);
                    if(bkc>=0) return (bits<<8)|(bkc&0xFF);
                }
            }
        }
    }
    return -1;
}

/* ── Data structures ──────────────────────────────────────────────────── */
typedef enum { ACT_TAP, ACT_DOWN, ACT_UP, ACT_TEXT, ACT_DELAY, ACT_RAW } ActionType;

typedef struct {
    ActionType type;
    char key[MAX_KEY_LEN];
    char text[MAX_TEXT_LEN];
    int  ms;
    uint8_t raw_byte;
} Action;

typedef struct { Action actions[MAX_ACTIONS]; int count; } Macro;

typedef struct {
    Macro macros[MAX_MACROS];
    int   count, buf_size, dirty, cached_used_bytes;
} MacroState;

typedef struct {
    uint16_t keys[MAX_LAYERS][KB_ROWS][KB_COLS];
    uint16_t enc[MAX_LAYERS][3][2]; /* [layer][enc_idx 0-2][0=CCW,1=CW] */
    int layers, loaded;
} KeymapState;

typedef enum { TAB_MACROS, TAB_KEYMAP } Tab;

typedef struct {
    Tab tab;
    int macro_sel, macro_scroll;
    int layer, kmap_row, kmap_col;
    int kmap_view;  /* 0=ascii layout, 1=raw grid */
    char status[256];
    int  status_err;
} UIState;

/* ── HID helpers ──────────────────────────────────────────────────────── */
static hid_device *via_open(char *err, int errsz) {
    struct hid_device_info *devs = hid_enumerate(VID, PID);
    hid_device *dev = NULL;
    for (struct hid_device_info *d = devs; d; d = d->next) {
        if (d->usage_page == VIA_USAGE_PAGE && d->usage == VIA_USAGE) {
            dev = hid_open_path(d->path);
            break;
        }
    }
    hid_free_enumeration(devs);
    if (!dev) { snprintf(err,errsz,"DOIO KB16-01 not found — is it plugged in?"); return NULL; }
    hid_set_nonblocking(dev, 0);
    return dev;
}

static int via_cmd(hid_device *dev, uint8_t *data, int dlen, uint8_t *out, int outsz) {
    uint8_t buf[33]={0};
    if(dlen>32)dlen=32;
    memcpy(buf+1,data,dlen);
    if(hid_write(dev,buf,33)<0) return -1;
    return hid_read_timeout(dev,out,outsz<32?outsz:32,1000);
}

/* ── Macro HID ────────────────────────────────────────────────────────── */
static int macro_read_raw(hid_device *dev, int *cnt, int *bsz,
                           uint8_t *raw, int rawmax, char *err, int errsz) {
    uint8_t cmd[4],resp[32];
    cmd[0]=CMD_MACRO_COUNT;
    if(via_cmd(dev,cmd,1,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
    *cnt=resp[1];
    cmd[0]=CMD_MACRO_SIZE;
    if(via_cmd(dev,cmd,1,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
    int sz=(resp[1]<<8)|resp[2];
    if(sz>rawmax)sz=rawmax;
    *bsz=sz;
    for(int off=0;off<sz;off+=28){
        int chunk=sz-off<28?sz-off:28;
        cmd[0]=CMD_MACRO_GET; cmd[1]=off>>8; cmd[2]=off&0xFF; cmd[3]=chunk;
        if(via_cmd(dev,cmd,4,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
        memcpy(raw+off,resp+4,chunk);
    }
    return 0;
}

static int macro_write_raw(hid_device *dev, uint8_t *data, int dlen,
                             int bufsz, char *err, int errsz) {
    uint8_t buf[MAX_BUF]={0};
    if(dlen>bufsz)dlen=bufsz;
    memcpy(buf,data,dlen);
    uint8_t cmd[36],resp[32];
    for(int off=0;off<bufsz;off+=28){
        int chunk=bufsz-off<28?bufsz-off:28;
        cmd[0]=CMD_MACRO_SET; cmd[1]=off>>8; cmd[2]=off&0xFF; cmd[3]=chunk;
        memcpy(cmd+4,buf+off,chunk);
        if(via_cmd(dev,cmd,4+chunk,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
    }
    return 0;
}

/* ── Keymap HID ───────────────────────────────────────────────────────── */
static int keymap_read(hid_device *dev, KeymapState *ks, char *err, int errsz) {
    int total=ks->layers*KB_ROWS*KB_COLS*2;
    uint8_t buf[MAX_BUF]={0},cmd[4],resp[32];
    for(int off=0;off<total;off+=28){
        int chunk=total-off<28?total-off:28;
        cmd[0]=CMD_KMAP_GET; cmd[1]=off>>8; cmd[2]=off&0xFF; cmd[3]=chunk;
        if(via_cmd(dev,cmd,4,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
        memcpy(buf+off,resp+4,chunk);
    }
    for(int la=0;la<ks->layers;la++)
        for(int ro=0;ro<KB_ROWS;ro++)
            for(int co=0;co<KB_COLS;co++){
                int idx=(la*KB_ROWS*KB_COLS+ro*KB_COLS+co)*2;
                ks->keys[la][ro][co]=((uint16_t)buf[idx]<<8)|buf[idx+1];
            }
    return 0;
}

static int keymap_set_key(hid_device *dev, int la, int ro, int co,
                           uint16_t kc, char *err, int errsz) {
    uint8_t cmd[6],resp[32];
    cmd[0]=CMD_KC_SET; cmd[1]=la; cmd[2]=ro; cmd[3]=co;
    cmd[4]=(kc>>8)&0xFF; cmd[5]=kc&0xFF;
    if(via_cmd(dev,cmd,6,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
    return 0;
}

/* VIAL vial_get_encoder: [0xFE, 0x03, layer, encoder_idx]
 * Response bytes 0-1 = CCW keycode, bytes 2-3 = CW keycode */
static int encoder_read(hid_device *dev, KeymapState *ks, char *err, int errsz) {
    uint8_t cmd[4],resp[32];
    for(int la=0;la<ks->layers;la++)
        for(int ei=0;ei<3;ei++){
            cmd[0]=VIAL_PREFIX; cmd[1]=VIAL_GET_ENCODER; cmd[2]=la; cmd[3]=ei;
            memset(resp,0,sizeof resp);
            if(via_cmd(dev,cmd,4,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
            ks->enc[la][ei][0]=((uint16_t)resp[0]<<8)|resp[1]; /* CCW */
            ks->enc[la][ei][1]=((uint16_t)resp[2]<<8)|resp[3]; /* CW  */
        }
    return 0;
}

/* VIAL vial_set_encoder: [0xFE, 0x04, layer, encoder_idx, direction, kc_hi, kc_lo] */
static int encoder_set(hid_device *dev, int la, int ei, int cw, uint16_t kc,
                        char *err, int errsz) {
    uint8_t cmd[7],resp[32];
    cmd[0]=VIAL_PREFIX; cmd[1]=VIAL_SET_ENCODER;
    cmd[2]=la; cmd[3]=ei; cmd[4]=cw;
    cmd[5]=(kc>>8)&0xFF; cmd[6]=kc&0xFF;
    if(via_cmd(dev,cmd,7,resp,32)<0){snprintf(err,errsz,"HID error");return -1;}
    return 0;
}

/* ── Macro codec ──────────────────────────────────────────────────────── */
static void buf_split(uint8_t *buf, int bufsz, int count,
                       uint8_t **slices, int *lens) {
    int si=0, start=0;
    for(int i=0;i<=bufsz&&si<count;i++){
        if(i==bufsz||buf[i]==0){
            slices[si]=buf+start; lens[si]=i-start;
            si++; start=i+1;
        }
    }
    for(;si<count;si++){slices[si]=NULL;lens[si]=0;}
}

static void decode_macro(uint8_t *data, int len, Macro *m) {
    m->count=0;
    if(!data||len<=0) return;
    int j=0;
    while(j<len&&m->count<MAX_ACTIONS){
        uint8_t b=data[j];
        Action *a=&m->actions[m->count];
        if(b==SS_PREFIX&&j+1<len){
            uint8_t act=data[j+1];
            if((act==SS_TAP||act==SS_DOWN||act==SS_UP)&&j+2<len){
                uint8_t kc=data[j+2];
                a->type=(act==SS_TAP)?ACT_TAP:(act==SS_DOWN)?ACT_DOWN:ACT_UP;
                const char *n=kc8_name(kc);
                if(n) snprintf(a->key,MAX_KEY_LEN,"%s",n);
                else  snprintf(a->key,MAX_KEY_LEN,"0x%02X",kc);
                m->count++; j+=3;
            } else if(act==SS_DELAY&&j+3<len){
                a->type=ACT_DELAY;
                a->ms=(data[j+2]-1)+(data[j+3]-1)*255;
                m->count++; j+=4;
            } else { a->type=ACT_RAW; a->raw_byte=b; m->count++; j++; }
        } else if(b>=0x20&&b<0x7F&&b!=SS_PREFIX){
            int start=j;
            while(j<len&&data[j]>=0x20&&data[j]<0x7F&&data[j]!=SS_PREFIX) j++;
            int run=j-start; if(run>MAX_TEXT_LEN-1)run=MAX_TEXT_LEN-1;
            a->type=ACT_TEXT; memcpy(a->text,data+start,run); a->text[run]='\0';
            m->count++;
        } else { a->type=ACT_RAW; a->raw_byte=b; m->count++; j++; }
    }
}

static int encode_macro(Macro *m, uint8_t *out, int outsz) {
    int len=0;
    for(int i=0;i<m->count;i++){
        Action *a=&m->actions[i];
        if(a->type==ACT_TEXT){
            int tl=(int)strlen(a->text);
            if(len+tl>outsz) return -1;
            memcpy(out+len,a->text,tl); len+=tl;
        } else if(a->type==ACT_TAP||a->type==ACT_DOWN||a->type==ACT_UP){
            if(len+3>outsz) return -1;
            uint8_t code=(a->type==ACT_TAP)?SS_TAP:(a->type==ACT_DOWN)?SS_DOWN:SS_UP;
            int kc=kc8_code(a->key);
            if(kc<0) kc=(int)strtol(a->key,NULL,0);
            out[len++]=SS_PREFIX; out[len++]=code; out[len++]=(uint8_t)kc;
        } else if(a->type==ACT_DELAY){
            if(len+4>outsz) return -1;
            int ms=a->ms<1?1:a->ms;
            out[len++]=SS_PREFIX; out[len++]=SS_DELAY;
            out[len++]=(uint8_t)(ms%255+1); out[len++]=(uint8_t)(ms/255+1);
        } else { if(len+1>outsz) return -1; out[len++]=a->raw_byte; }
    }
    return len;
}

static int macros_to_buf(MacroState *ms, uint8_t *out, int outsz) {
    int pos=0;
    for(int i=0;i<ms->count;i++){
        int avail=outsz-pos-1;
        if(avail<0) return -1;
        int n=encode_macro(&ms->macros[i],out+pos,avail);
        if(n<0) return -1;
        pos+=n; out[pos++]=0;
    }
    return pos;
}

static void macro_update_cache(MacroState *ms) {
    uint8_t tmp[MAX_BUF];
    int n=macros_to_buf(ms,tmp,sizeof tmp);
    ms->cached_used_bytes=(n<0)?0:n;
}

/* ── Macro text format ────────────────────────────────────────────────── */
static void macro_to_text(Macro *m, char *out, int outsz) {
    int pos=0;
    for(int i=0;i<m->count;i++){
        Action *a=&m->actions[i];
        char line[600];
        switch(a->type){
            case ACT_TAP:   snprintf(line,sizeof line,"tap:   %s\n",a->key); break;
            case ACT_DOWN:  snprintf(line,sizeof line,"down:  %s\n",a->key); break;
            case ACT_UP:    snprintf(line,sizeof line,"up:    %s\n",a->key); break;
            case ACT_TEXT:  snprintf(line,sizeof line,"text:  %s\n",a->text); break;
            case ACT_DELAY: snprintf(line,sizeof line,"delay: %d\n",a->ms); break;
            case ACT_RAW:   snprintf(line,sizeof line,"raw:   0x%02X\n",a->raw_byte); break;
        }
        int ll=(int)strlen(line);
        if(pos+ll>=outsz-1) break;
        memcpy(out+pos,line,ll); pos+=ll;
    }
    out[pos]='\0';
}

static int macro_from_text(const char *text, Macro *m, char *err, int errsz) {
    m->count=0;
    const char *p=text; int lnum=0;
    while(*p){
        lnum++;
        const char *nl=strchr(p,'\n');
        int ll=nl?(int)(nl-p):(int)strlen(p);
        while(ll>0&&(p[ll-1]==' '||p[ll-1]=='\r'))ll--;
        if(ll==0||p[0]=='#'){p=nl?nl+1:p+strlen(p);continue;}
        char line[600]; if(ll>=600)ll=599;
        memcpy(line,p,ll); line[ll]='\0';
        p=nl?nl+1:p+strlen(p);
        char *colon=strchr(line,':');
        if(!colon){snprintf(err,errsz,"line %d: missing ':'",lnum);return -1;}
        *colon='\0';
        char *type=line, *val=colon+1;
        while(*val==' ')val++;
        char *te=type+(int)strlen(type)-1;
        while(te>=type&&*te==' ')*te--='\0';
        if(m->count>=MAX_ACTIONS){snprintf(err,errsz,"too many actions");return -1;}
        Action *a=&m->actions[m->count];
        if     (strcmp(type,"tap"  )==0){a->type=ACT_TAP;  snprintf(a->key, MAX_KEY_LEN, "%s",val);}
        else if(strcmp(type,"down" )==0){a->type=ACT_DOWN; snprintf(a->key, MAX_KEY_LEN, "%s",val);}
        else if(strcmp(type,"up"   )==0){a->type=ACT_UP;   snprintf(a->key, MAX_KEY_LEN, "%s",val);}
        else if(strcmp(type,"text" )==0){a->type=ACT_TEXT; snprintf(a->text,MAX_TEXT_LEN,"%s",val);}
        else if(strcmp(type,"delay")==0){a->type=ACT_DELAY;a->ms=atoi(val);}
        else if(strcmp(type,"raw"  )==0){a->type=ACT_RAW;  a->raw_byte=(uint8_t)strtol(val,NULL,0);}
        else{snprintf(err,errsz,"line %d: unknown type '%s'",lnum,type);return -1;}
        m->count++;
    }
    return 0;
}

/* ── Macro summary (one-line) ─────────────────────────────────────────── */
static void macro_summary(Macro *m, char *out, int outsz) {
    if(m->count==0){snprintf(out,outsz,"(empty)");return;}
    char buf[512]; int bpos=0; buf[0]='\0';
    char held[16][MAX_KEY_LEN]; int held_n=0;
    int first=1;
    for(int i=0;i<m->count;i++){
        Action *a=&m->actions[i];
        char part[128]; int ppos=0; part[0]='\0';
        if(a->type==ACT_DOWN&&held_n<16){
            char kn[MAX_KEY_LEN]; snprintf(kn,MAX_KEY_LEN,"%s",a->key);
            char *kp=kn; if(strncmp(kp,"KC_",3)==0)kp+=3;
            snprintf(held[held_n++],MAX_KEY_LEN,"%s",kp);
        } else if(a->type==ACT_UP){
            char kn[MAX_KEY_LEN]; snprintf(kn,MAX_KEY_LEN,"%s",a->key);
            char *kp=kn; if(strncmp(kp,"KC_",3)==0)kp+=3;
            for(int h=0;h<held_n;h++) if(strcmp(held[h],kp)==0){
                for(int hh=h;hh<held_n-1;hh++) memcpy(held[hh],held[hh+1],MAX_KEY_LEN);
                held_n--; break;
            }
        } else if(a->type==ACT_TAP){
            char kn[MAX_KEY_LEN]; snprintf(kn,MAX_KEY_LEN,"%s",a->key);
            char *kp=kn; if(strncmp(kp,"KC_",3)==0)kp+=3;
            for(int h=0;h<held_n;h++)
                ppos+=snprintf(part+ppos,sizeof(part)-ppos,"%s+",held[h]);
            ppos+=snprintf(part+ppos,sizeof(part)-ppos,"%s",kp);
        } else if(a->type==ACT_TEXT){
            ppos+=snprintf(part+ppos,sizeof(part)-ppos,"\"%s\"",a->text);
        } else if(a->type==ACT_DELAY){
            ppos+=snprintf(part+ppos,sizeof(part)-ppos,"[%dms]",a->ms);
        }
        (void)ppos;
        if(part[0]){
            if(!first) bpos+=snprintf(buf+bpos,sizeof(buf)-bpos," > ");
            bpos+=snprintf(buf+bpos,sizeof(buf)-bpos,"%s",part);
            first=0;
        }
    }
    snprintf(out,outsz,"%s",buf[0]?buf:"(empty)");
}

/* ── Drawing ──────────────────────────────────────────────────────────── */
#define SIDEBAR_W    28
#define KMAP_SIDE_W  20
#define CELL_W       11

static void fill_line(int row, int col, int w, int pair, int attr) {
    if(pair) attron(COLOR_PAIR(pair)|attr);
    else if(attr) attron(attr);
    mvhline(row,col,' ',w);
    if(pair) attroff(COLOR_PAIR(pair)|attr);
    else if(attr) attroff(attr);
}

static void draw_title_bar(UIState *ui) {
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    fill_line(0,0,COLS,CP_TITLE,A_BOLD);
    mvprintw(0,1,"kb-macro  DOIO KB16-01");
    const char *tl=(ui->tab==TAB_MACROS)?"[ MACROS ]":"[ KEYMAP ]";
    mvprintw(0,COLS-(int)strlen(tl)-2,"%s",tl);
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);
}

static void draw_fkey_bar(UIState *ui) {
    int row=LINES-1;
    fill_line(row,0,COLS,CP_FKEY_BG,0);
    typedef struct{const char*k;const char*l;} FKey;
    FKey m[]={{"F1","Help"},{"F2","Edit"},{"F3","Clear"},
               {"F5","Write"},{"F6","Keymap"},{"F9","Reload"},{"F10","Quit"},{NULL,NULL}};
    FKey k[]={{"F1","Help"},{"F2","Edit"},{"F3","Clear"},
               {"F5","Prev"},{"F6","Macros"},{"F7","Next"},
               {"v","View"},{"F9","Reload"},{"F10","Quit"},{NULL,NULL}};
    FKey *items=(ui->tab==TAB_MACROS)?m:k;
    int col=0;
    for(int i=0;items[i].k;i++){
        attron(COLOR_PAIR(CP_FKEY)|A_BOLD);
        mvprintw(row,col,"%s",items[i].k);
        attroff(COLOR_PAIR(CP_FKEY)|A_BOLD);
        attron(COLOR_PAIR(CP_FKEY_BG));
        printw("%s ",items[i].l);
        attroff(COLOR_PAIR(CP_FKEY_BG));
        col+=(int)strlen(items[i].k)+(int)strlen(items[i].l)+1;
    }
}

static void draw_status(UIState *ui) {
    int row=LINES-2;
    fill_line(row,0,COLS,0,0);
    if(!ui->status[0]) return;
    if(ui->status_err) attron(COLOR_PAIR(CP_DOWN)|A_BOLD);
    else               attron(COLOR_PAIR(CP_MACRO_KC));
    mvprintw(row,1,"%s",ui->status);
    if(ui->status_err) attroff(COLOR_PAIR(CP_DOWN)|A_BOLD);
    else               attroff(COLOR_PAIR(CP_MACRO_KC));
}

/* ── Macro pane ───────────────────────────────────────────────────────── */
static void draw_macro_pane(MacroState *ms, UIState *ui) {
    int top=1, bot=LINES-2;
    int h=bot-top;
    int sep=SIDEBAR_W;

    /* sidebar header */
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    mvprintw(top,0," %-*s",sep-1,"Macros");
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    /* vertical separator */
    for(int r=top+1;r<bot;r++) mvaddch(r,sep,ACS_VLINE);

    /* scroll to keep selection visible */
    int list_h=h-3;
    if(list_h<1)list_h=1;
    if(ui->macro_sel<ui->macro_scroll) ui->macro_scroll=ui->macro_sel;
    if(ui->macro_sel>=ui->macro_scroll+list_h) ui->macro_scroll=ui->macro_sel-list_h+1;
    if(ui->macro_scroll<0)ui->macro_scroll=0;

    /* macro list */
    for(int vi=0;vi<list_h;vi++){
        int mi=vi+ui->macro_scroll;
        int row=top+1+vi;
        fill_line(row,0,sep,0,0);
        if(mi>=ms->count) continue;
        char sum[80]; macro_summary(&ms->macros[mi],sum,sizeof sum);
        int sel=(mi==ui->macro_sel);
        if(sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD);
        mvprintw(row,0," M%02d  ",mi);
        /* truncate summary */
        int used=7, avail=sep-used-1; if(avail<0)avail=0;
        if(avail<(int)strlen(sum))sum[avail]='\0';
        printw("%s",sum);
        int pr=used+(int)strlen(sum);
        for(int x=pr;x<sep;x++) addch(' ');
        if(sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
    }

    /* bytes used footer */
    int used=ms->cached_used_bytes;
    attron(A_DIM);
    fill_line(bot-1,0,sep,0,A_DIM);
    mvprintw(bot-1,1,"%d / %d bytes",used,ms->buf_size);
    attroff(A_DIM);

    /* right panel header */
    int rc=sep+1, rw=COLS-rc;
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    fill_line(top,rc,rw,CP_TITLE,A_BOLD);
    if(ms->dirty)
        mvprintw(top,rc," M%02d  [unsaved — press F5 to write]",ui->macro_sel);
    else
        mvprintw(top,rc," M%02d",ui->macro_sel);
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    /* clear detail area */
    for(int r=top+1;r<bot;r++) fill_line(r,rc,rw,0,0);

    /* action detail */
    if(ui->macro_sel<0||ui->macro_sel>=ms->count) return;
    Macro *m=&ms->macros[ui->macro_sel];
    int dr=top+1;
    if(m->count==0){
        attron(A_DIM|A_ITALIC);
        mvprintw(dr,rc+2,"(empty — press F2 to edit)");
        attroff(A_DIM|A_ITALIC);
        return;
    }
    for(int i=0;i<m->count&&dr<bot-1;i++,dr++){
        Action *a=&m->actions[i];
        int pair,bold; const char *icon,*tname;
        switch(a->type){
            case ACT_TAP:   pair=CP_MACRO_KC;bold=1;icon=">";tname="tap  "; break;
            case ACT_DOWN:  pair=CP_DOWN;    bold=1;icon="v";tname="down "; break;
            case ACT_UP:    pair=CP_UP;      bold=1;icon="^";tname="up   "; break;
            case ACT_TEXT:  pair=CP_TITLE;   bold=1;icon="\"";tname="text "; break;
            case ACT_DELAY: pair=CP_DELAY;   bold=1;icon="~";tname="delay"; break;
            default:        pair=0;          bold=0;icon="?";tname="raw  "; break;
        }
        if(pair) attron(COLOR_PAIR(pair)|(bold?A_BOLD:0));
        mvprintw(dr,rc+2,"%s  %s  ",icon,tname);
        if(pair) attroff(COLOR_PAIR(pair)|(bold?A_BOLD:0));
        switch(a->type){
            case ACT_TAP: case ACT_DOWN: case ACT_UP: printw("%s",a->key); break;
            case ACT_TEXT:  attron(COLOR_PAIR(CP_TITLE));printw("\"%s\"",a->text);attroff(COLOR_PAIR(CP_TITLE)); break;
            case ACT_DELAY: attron(COLOR_PAIR(CP_DELAY));printw("%d ms",a->ms);attroff(COLOR_PAIR(CP_DELAY)); break;
            case ACT_RAW:   attron(A_DIM);printw("0x%02X",a->raw_byte);attroff(A_DIM); break;
        }
    }
}

/* ── Keymap pane ──────────────────────────────────────────────────────── */
static int kc16_cpair(uint16_t kc) {
    if(kc==0x0000||kc==0x0001) return 0; /* dim via A_DIM */
    if(kc>=0x5100&&kc<=0x57FF) return CP_LAYER_KC;
    if(kc>=0x7700&&kc<=0x77FF) return CP_MACRO_KC;
    if(kc>=0x0100&&kc<=0x0FFF) return CP_DELAY;
    return 0;
}

static int enc_has_data(KeymapState *ks) {
    for(int la=0;la<ks->layers;la++)
        for(int ei=0;ei<3;ei++)
            for(int cw=0;cw<=1;cw++)
                if(ks->enc[la][ei][cw]) return 1;
    return 0;
}

static void draw_keymap_ascii(KeymapState *ks, UIState *ui); /* forward decl */

static void draw_keymap_pane(KeymapState *ks, UIState *ui) {
    /* branch to ASCII layout view if selected */
    if(ui->kmap_view==0){ draw_keymap_ascii(ks,ui); /* still draw sidebar below */ }

    int top=1, bot=LINES-2;
    int h=bot-top;
    int sep=KMAP_SIDE_W;
    int rc=sep+1, rw=COLS-rc;

    /* sidebar header */
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    mvprintw(top,0," %-*s",sep-1,"Layers");
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    for(int r=top+1;r<bot;r++) mvaddch(r,sep,ACS_VLINE);

    /* layer list */
    for(int la=0;la<ks->layers&&la<h-6;la++){
        int row=top+1+la;
        fill_line(row,0,sep,0,0);
        int sel=(la==ui->layer);
        if(sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD);
        mvprintw(row,1,"%s Layer %d",sel?">":" ",la);
        if(sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
    }

    /* encoder section in sidebar — only if firmware exposes rotary data */
    int er=top+1+ks->layers+1;
    if(er<bot && enc_has_data(ks)){
        attron(A_DIM|A_BOLD); mvprintw(er,1,"Encoders"); attroff(A_DIM|A_BOLD);
        for(int ei=0;ei<3&&er+1+ei*2+1<bot;ei++){
            char cwn[16],ccwn[16];
            kc16_name(ks->enc[ui->layer][ei][1],cwn,sizeof cwn); cwn[10]='\0';
            kc16_name(ks->enc[ui->layer][ei][0],ccwn,sizeof ccwn); ccwn[10]='\0';
            int r2=er+1+ei*2;
            fill_line(r2,  0,sep,0,0);
            fill_line(r2+1,0,sep,0,0);
            attron(A_DIM);
            mvprintw(r2,  1," E%d > %-10s",ei+1,cwn);
            mvprintw(r2+1,1,"    < %-10s",ccwn);
            attroff(A_DIM);
        }
    }

    if(ui->kmap_view==0) return; /* ASCII view already drawn above */

    /* right panel: grid header */
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    fill_line(top,rc,rw,CP_TITLE,A_BOLD);
    mvprintw(top,rc," Layer %-2d  ",ui->layer);
    for(int c=0;c<KB_COLS;c++) printw("C%-*d",CELL_W-1,c);
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    /* clear grid area */
    for(int r=top+1;r<bot;r++) fill_line(r,rc,rw,0,0);

    /* grid rows */
    for(int r=0;r<KB_ROWS&&top+1+r<bot;r++){
        int row=top+1+r;
        attron(A_BOLD|A_DIM); mvprintw(row,rc," R%d ",r); attroff(A_BOLD|A_DIM);
        for(int c=0;c<KB_COLS;c++){
            uint16_t kc=ks->keys[ui->layer][r][c];
            char name[32]; kc16_name(kc,name,sizeof name);
            int cp=kc16_cpair(kc);
            int sel=(r==ui->kmap_row&&c==ui->kmap_col);
            int dim=(kc==0x0000||kc==0x0001);
            if(sel)       attron(COLOR_PAIR(CP_SEL)|A_BOLD);
            else if(cp)   attron(COLOR_PAIR(cp)|A_BOLD);
            else if(dim)  attron(A_DIM);
            char cell[32]; snprintf(cell,sizeof cell,"%-.*s",CELL_W-1,name);
            printw("%s ",cell);
            if(sel)       attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
            else if(cp)   attroff(COLOR_PAIR(cp)|A_BOLD);
            else if(dim)  attroff(A_DIM);
        }
    }
}

/* ── Keymap ASCII layout view ─────────────────────────────────────────── */
/*
 * Physical layout of DOIO KB16-01:
 *  +--------------------------------------------------+
 *  | [K01  ] [K02  ] [K03  ] [K04  ]  (E1)  (E2)     |
 *  |                                                  |
 *  | [K05  ] [K06  ] [K07  ] [K08  ]                  |
 *  |                                   +------+       |
 *  | [K09  ] [K10  ] [K11  ] [K12  ]   |  E3  |       |
 *  |                                   +------+       |
 *  | [K13  ] [K14  ] [K15  ] [K16  ]                  |
 *  +--------------------------------------------------+
 *  E1 > ...  E1 < ...    E2 > ...  E2 < ...
 *  E3 > ...  E3 < ...
 *
 * Matrix mapping (assumed):
 *   K01-K16  : keys[layer][row 0-3][col 0-3]
 *   E1 click : keys[layer][0][4]
 *   E2 click : keys[layer][1][4]
 *   E3 click : keys[layer][2][4]
 *   E1 CW/CCW: enc[layer][0][1/0]
 *   E2 CW/CCW: enc[layer][1][1/0]
 *   E3 CW/CCW: enc[layer][2][1/0]
 */
#define KB_KEY_W   8   /* [XXXXXX] */
#define KB_KEY_SPC 1
#define KB_KEYS_W  (4*KB_KEY_W + 3*KB_KEY_SPC)  /* 35 */
#define KB_ENC_X   (KB_KEYS_W + 3)              /* encoder area x-offset in box: 38 */
#define KB_BOX_W   52                           /* box total width incl borders */

static void draw_kb_key(int row, int col, uint16_t kc, int selected) {
    char name[32]; kc16_name(kc,name,sizeof name); name[6]='\0';
    int cp=kc16_cpair(kc), dim=(kc==0x0000||kc==0x0001);
    if(selected)    attron(COLOR_PAIR(CP_SEL)|A_BOLD);
    else if(cp)     attron(COLOR_PAIR(cp)|A_BOLD);
    else if(dim)    attron(A_DIM);
    mvprintw(row,col,"[%-6s]",name);
    if(selected)    attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
    else if(cp)     attroff(COLOR_PAIR(cp)|A_BOLD);
    else if(dim)    attroff(A_DIM);
}

static void draw_keymap_ascii(KeymapState *ks, UIState *ui) {
    int top=1, bot=LINES-2;
    int sep=KMAP_SIDE_W;
    int rc=sep+1, rw=COLS-rc;

    /* header */
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    fill_line(top,rc,rw,CP_TITLE,A_BOLD);
    mvprintw(top,rc," Layer %-2d  arrows:move  Enter:edit  c/x:enc CW/CCW  [/]:layer  v:grid",
        ui->layer);
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    /* clear content */
    for(int r=top+1;r<bot;r++) fill_line(r,rc,rw,0,0);

    /* box origin */
    int bx=rc+1;   /* left border column */
    int by=top+1;  /* top border row */

    if(by+9>=bot||bx+KB_BOX_W>=COLS) return; /* terminal too small */

    /* top border */
    mvaddch(by,bx,'+'); mvhline(by,bx+1,'-',KB_BOX_W-2); mvaddch(by,bx+KB_BOX_W-1,'+');

    /* enc click label column (right of box) */
    int lx=bx+KB_BOX_W+1;

    /* row helpers: inner rows are by+1 .. by+7, bottom border by+8 */
    /* row offsets: r0=by+1, r0b=by+2, r1=by+3, r1t=by+4, r2=by+5, r2b=by+6, r3=by+7 */
    int rows[7]; for(int i=0;i<7;i++) rows[i]=by+1+i;

    /* draw all 7 inner rows with side borders */
    for(int i=0;i<7;i++){
        mvaddch(rows[i],bx,'|');
        mvaddch(rows[i],bx+KB_BOX_W-1,'|');
    }

    /* bottom border */
    mvaddch(by+8,bx,'+'); mvhline(by+8,bx+1,'-',KB_BOX_W-2); mvaddch(by+8,bx+KB_BOX_W-1,'+');

    /* ── row 0: K01-K04 + (E1) (E2) ── */
    for(int c=0;c<4;c++)
        draw_kb_key(rows[0], bx+1+c*(KB_KEY_W+KB_KEY_SPC),
                    ks->keys[ui->layer][0][c],
                    ui->kmap_row==0&&ui->kmap_col==c);

    int e1_sel=(ui->kmap_col==4&&ui->kmap_row==0);
    int e2_sel=(ui->kmap_col==4&&ui->kmap_row==1);
    if(e1_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD); else attron(A_DIM);
    mvprintw(rows[0], bx+1+KB_ENC_X,     "(E1)");
    if(e1_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD); else attroff(A_DIM);
    if(e2_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD); else attron(A_DIM);
    mvprintw(rows[0], bx+1+KB_ENC_X+5,   "(E2)");
    if(e2_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD); else attroff(A_DIM);

    /* enc click labels right of box */
    if(lx+18<COLS){
        char e1n[16],e2n[16],e3n[16];
        kc16_name(ks->keys[ui->layer][0][4],e1n,sizeof e1n); e1n[12]='\0';
        kc16_name(ks->keys[ui->layer][1][4],e2n,sizeof e2n); e2n[12]='\0';
        kc16_name(ks->keys[ui->layer][2][4],e3n,sizeof e3n); e3n[12]='\0';
        if(e1_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD);
        mvprintw(rows[0],lx,"E1 o %s",e1n);
        if(e1_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
        if(e2_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD);
        mvprintw(rows[1],lx,"E2 o %s",e2n);
        if(e2_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
        int e3_sel=(ui->kmap_col==4&&ui->kmap_row==2);
        if(e3_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD);
        mvprintw(rows[4],lx,"E3 o %s",e3n);
        if(e3_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD);
    }

    /* ── row 1 (blank gap) ── already cleared ── */

    /* ── row 2 (r1): K05-K08 ── */
    for(int c=0;c<4;c++)
        draw_kb_key(rows[2], bx+1+c*(KB_KEY_W+KB_KEY_SPC),
                    ks->keys[ui->layer][1][c],
                    ui->kmap_row==1&&ui->kmap_col==c);

    /* ── row 3 (r1t): E3 top border ── */
    attron(A_DIM);
    mvprintw(rows[3], bx+1+KB_ENC_X, "+------+");
    attroff(A_DIM);

    /* ── row 4 (r2): K09-K12 + E3 center ── */
    for(int c=0;c<4;c++)
        draw_kb_key(rows[4], bx+1+c*(KB_KEY_W+KB_KEY_SPC),
                    ks->keys[ui->layer][2][c],
                    ui->kmap_row==2&&ui->kmap_col==c);

    int e3_sel=(ui->kmap_col==4&&ui->kmap_row==2);
    if(e3_sel) attron(COLOR_PAIR(CP_SEL)|A_BOLD); else attron(A_DIM);
    mvprintw(rows[4], bx+1+KB_ENC_X, "| E3  |");
    if(e3_sel) attroff(COLOR_PAIR(CP_SEL)|A_BOLD); else attroff(A_DIM);

    /* ── row 5 (r2b): E3 bottom border ── */
    attron(A_DIM);
    mvprintw(rows[5], bx+1+KB_ENC_X, "+------+");
    attroff(A_DIM);

    /* ── row 6 (r3): K13-K16 ── */
    for(int c=0;c<4;c++)
        draw_kb_key(rows[6], bx+1+c*(KB_KEY_W+KB_KEY_SPC),
                    ks->keys[ui->layer][3][c],
                    ui->kmap_row==3&&ui->kmap_col==c);

    /* ── encoder CW/CCW section below box (only if firmware exposes data) ── */
    int enc_row=by+9+1;
    if(enc_row+3<bot && enc_has_data(ks)){
        attron(A_DIM|A_BOLD);
        mvprintw(enc_row,bx,"Encoder rotary:");
        attroff(A_DIM|A_BOLD);
        const char *enames[]={"E1","E2","E3"};
        for(int ei=0;ei<3&&enc_row+1+ei<bot;ei++){
            char cwn[16],ccwn[16];
            kc16_name(ks->enc[ui->layer][ei][1],cwn, sizeof cwn); cwn[12]='\0';
            kc16_name(ks->enc[ui->layer][ei][0],ccwn,sizeof ccwn); ccwn[12]='\0';
            attron(A_DIM);
            mvprintw(enc_row+1+ei, bx, "  %s  > %-14s < %s",
                enames[ei], cwn, ccwn);
            attroff(A_DIM);
        }
    }
}

/* ── Help overlay ─────────────────────────────────────────────────────── */
static void draw_help(Tab tab) {
    int bh=22,bw=54,sy=(LINES-bh)/2,sx=(COLS-bw)/2;
    attron(COLOR_PAIR(CP_TITLE)|A_BOLD);
    mvhline(sy,sx,ACS_HLINE,bw); mvhline(sy+bh,sx,ACS_HLINE,bw);
    mvvline(sy,sx,ACS_VLINE,bh); mvvline(sy,sx+bw,ACS_VLINE,bh);
    mvaddch(sy,sx,ACS_ULCORNER); mvaddch(sy,sx+bw,ACS_URCORNER);
    mvaddch(sy+bh,sx,ACS_LLCORNER); mvaddch(sy+bh,sx+bw,ACS_LRCORNER);
    for(int r=sy+1;r<sy+bh;r++) fill_line(r,sx+1,bw-1,0,0);
    mvprintw(sy+1,sx+2,"kb-macro Help");
    attroff(COLOR_PAIR(CP_TITLE)|A_BOLD);

    const char *m[]={
        "Navigation","  Up/Down    move macro selection",
        "  F6/Tab    switch to Keymap","",
        "Macro Actions","  F2 / e    edit macro in $EDITOR",
        "  F3 / d    clear macro","  F5 / w    write all macros to keyboard","",
        "Macro text format (in editor):","  tap:   KC_A   down: KC_LCTL",
        "  up:    KC_LCTL  text: hello  delay: 200","",
        "  F9 / r    reload from keyboard",
        "  F10 / q   quit",NULL};
    const char *k[]={
        "Navigation","  Arrows    move grid cursor",
        "  [/]       prev/next layer (also F5/F7)","  F6/Tab    switch to Macros","",
        "Keymap Actions","  F2/Enter  edit selected cell",
        "  F3 / d    set cell to KC_TRNS",
        "  c         edit CW encoder","  x         edit CCW encoder","",
        "Keycodes: KC_A  MO(1)  TG(2)  M0",
        "          LCTL+LSFT(KC_T)  KC_TRNS",
        "  F9/r reload   F10/q quit",NULL};
    const char **lines=(tab==TAB_MACROS)?m:k;
    int row=sy+3;
    for(int i=0;lines[i]&&row<sy+bh;i++,row++){
        if(lines[i][0]&&lines[i][0]!=' ')attron(A_BOLD);
        mvprintw(row,sx+3,"%s",lines[i]);
        if(lines[i][0]&&lines[i][0]!=' ')attroff(A_BOLD);
    }
    attron(A_DIM);
    mvprintw(sy+bh-1,sx+2,"Press any key to close");
    attroff(A_DIM);
    refresh(); getch();
}

/* ── Inline input ─────────────────────────────────────────────────────── */
static int prompt_input(const char *prompt, const char *current,
                         char *out, int outsz) {
    int row=LINES-2;
    fill_line(row,0,COLS,0,0);
    int px=(int)strlen(prompt);
    char buf[256]=""; int pos=0;
    if(current){snprintf(buf,sizeof buf,"%s",current);pos=(int)strlen(buf);}
    curs_set(1);
    for(;;){
        fill_line(row,0,COLS,0,0);
        mvprintw(row,0,"%s",prompt);
        attron(A_BOLD); mvprintw(row,px,"%s",buf); attroff(A_BOLD);
        move(row,px+pos); refresh();
        int ch=getch();
        if(ch==27){curs_set(0);fill_line(row,0,COLS,0,0);return 0;}
        if(ch=='\n'||ch=='\r'||ch==KEY_ENTER){
            curs_set(0); snprintf(out,outsz,"%s",buf);
            fill_line(row,0,COLS,0,0); return 1;
        }
        if(ch==KEY_BACKSPACE||ch==127||ch==8){
            if(pos>0){memmove(buf+pos-1,buf+pos,strlen(buf)-pos+1);pos--;}
        } else if(ch==KEY_LEFT){if(pos>0)pos--;}
        else if(ch==KEY_RIGHT){if(pos<(int)strlen(buf))pos++;}
        else if(ch==KEY_DC){if(pos<(int)strlen(buf))memmove(buf+pos,buf+pos+1,strlen(buf)-pos);}
        else if(isprint(ch)&&(int)strlen(buf)<outsz-1){
            memmove(buf+pos+1,buf+pos,strlen(buf)-pos+1);
            buf[pos++]=(char)ch;
        }
    }
}

/* ── $EDITOR integration ──────────────────────────────────────────────── */
static int edit_in_editor(Macro *m, char *err, int errsz) {
    char tmp[]="/tmp/kb-macro-XXXXXX";
    int fd=mkstemp(tmp); if(fd<0){snprintf(err,errsz,"mkstemp failed");return -1;}
    const char *hdr="# kb-macro — edit macro actions, save and quit to apply.\n"
                    "# Format:  tap: KC_A   down: KC_LCTL   up: KC_LCTL\n"
                    "#          text: hello world   delay: 200   raw: 0x01\n"
                    "# Delete all lines to produce an empty macro.\n#\n";
    write(fd,hdr,strlen(hdr));
    char text[MAX_ACTIONS*80+64]; macro_to_text(m,text,sizeof text);
    write(fd,text,strlen(text));
    close(fd);

    def_prog_mode(); endwin();
    const char *ed=getenv("EDITOR"); if(!ed||!*ed)ed="nano";
    char cmd[512]; snprintf(cmd,sizeof cmd,"%s \"%s\"",ed,tmp);
    int ret=system(cmd);
    reset_prog_mode(); refresh();

    if(ret!=0){unlink(tmp);snprintf(err,errsz,"Editor exited with error");return -1;}
    FILE *f=fopen(tmp,"r"); unlink(tmp);
    if(!f){snprintf(err,errsz,"Cannot read temp file");return -1;}
    char newtext[MAX_ACTIONS*80+256];
    int nr=(int)fread(newtext,1,sizeof newtext-1,f); fclose(f);
    newtext[nr]='\0';
    Macro tmp_m;
    if(macro_from_text(newtext,&tmp_m,err,errsz)<0)return -1;
    *m=tmp_m; return 0;
}

/* ── Write macros to keyboard ─────────────────────────────────────────── */
static void do_write_macros(MacroState *ms, UIState *ui) {
    uint8_t buf[MAX_BUF]; int n=macros_to_buf(ms,buf,sizeof buf);
    if(n<0||n>ms->buf_size){
        snprintf(ui->status,sizeof ui->status,
            "Buffer overflow: %d > %d bytes",n,ms->buf_size);
        ui->status_err=1; return;
    }
    char errbuf[256];
    hid_device *dev=via_open(errbuf,sizeof errbuf);
    if(!dev){snprintf(ui->status,sizeof ui->status,"%s",errbuf);ui->status_err=1;return;}

    snprintf(ui->status,sizeof ui->status,
        "Hold top-left + 4th-top keys for ~10 s to unlock...");
    ui->status_err=0; draw_status(ui); refresh();

    uint8_t cmd[4],resp[32];
    cmd[0]=VIAL_PREFIX; cmd[1]=VIAL_UNLOCK_START;
    via_cmd(dev,cmd,2,resp,32);
    struct timespec ts={0,200000000};
    int unlocked=0;
    /* This keyboard returns a countdown in resp[2] (50→0 at ~200 ms/tick).
     * Unlock is complete when resp[2] reaches 0. */
    for(int i=0;i<80;i++){
        nanosleep(&ts,NULL);
        cmd[0]=VIAL_PREFIX; cmd[1]=VIAL_UNLOCK_POLL;
        via_cmd(dev,cmd,2,resp,32);
        if(resp[2]==0){unlocked=1;break;}
    }
    if(!unlocked){
        hid_close(dev);
        snprintf(ui->status,sizeof ui->status,"Unlock timed out");
        ui->status_err=1; return;
    }
    if(macro_write_raw(dev,buf,n,ms->buf_size,errbuf,sizeof errbuf)<0){
        hid_close(dev);
        snprintf(ui->status,sizeof ui->status,"%s",errbuf);
        ui->status_err=1; return;
    }
    cmd[0]=VIAL_PREFIX; cmd[1]=VIAL_LOCK;
    via_cmd(dev,cmd,2,resp,32);
    hid_close(dev);
    ms->dirty=0;
    snprintf(ui->status,sizeof ui->status,"Macros written to keyboard!");
    ui->status_err=0;
}

/* ── Load ─────────────────────────────────────────────────────────────── */
static int load_macros(MacroState *ms, UIState *ui) {
    char err[256]; hid_device *dev=via_open(err,sizeof err);
    if(!dev){snprintf(ui->status,sizeof ui->status,"%s",err);ui->status_err=1;return -1;}
    uint8_t raw[MAX_BUF],cmd[4],resp[32]; int cnt,bsz,layers=4;
    cmd[0]=CMD_LAYER_COUNT;
    if(via_cmd(dev,cmd,1,resp,32)>0) layers=resp[1];
    if(macro_read_raw(dev,&cnt,&bsz,raw,sizeof raw,err,sizeof err)<0){
        hid_close(dev);snprintf(ui->status,sizeof ui->status,"%s",err);ui->status_err=1;return -1;
    }
    hid_close(dev);
    ms->count=cnt<MAX_MACROS?cnt:MAX_MACROS;
    ms->buf_size=bsz; ms->dirty=0;
    uint8_t *slices[MAX_MACROS]; int lens[MAX_MACROS];
    buf_split(raw,bsz,ms->count,slices,lens);
    for(int i=0;i<ms->count;i++) decode_macro(slices[i],lens[i],&ms->macros[i]);
    macro_update_cache(ms);
    snprintf(ui->status,sizeof ui->status,"Loaded %d macros (%d layers)",cnt,layers);
    ui->status_err=0;
    return layers;
}

static int load_keymap(KeymapState *ks, UIState *ui) {
    char err[256]; hid_device *dev=via_open(err,sizeof err);
    if(!dev){snprintf(ui->status,sizeof ui->status,"%s",err);ui->status_err=1;return -1;}
    uint8_t cmd[4],resp[32];
    if(!ks->layers){
        cmd[0]=CMD_LAYER_COUNT;
        if(via_cmd(dev,cmd,1,resp,32)>0)ks->layers=resp[1]; else ks->layers=4;
    }
    char e2[256];
    if(keymap_read(dev,ks,e2,sizeof e2)<0){
        hid_close(dev);snprintf(ui->status,sizeof ui->status,"%s",e2);ui->status_err=1;return -1;
    }
    encoder_read(dev,ks,e2,sizeof e2); /* best-effort; e2 gets raw resp bytes */
    hid_close(dev); ks->loaded=1;
    snprintf(ui->status,sizeof ui->status,"Keymap loaded");
    ui->status_err=0; return 0;
}

/* ── Persistent keymap HID handle ─────────────────────────────────────── */
static hid_device *kmap_dev = NULL;

static hid_device *kmap_dev_get(char *err, int errsz) {
    if(kmap_dev) return kmap_dev;
    kmap_dev=via_open(err,errsz);
    return kmap_dev;
}

static void kmap_dev_close(void) {
    if(kmap_dev){hid_close(kmap_dev);kmap_dev=NULL;}
}

/* ── Global state (too large for stack) ───────────────────────────────── */
static MacroState  ms;
static KeymapState ks;

/* ── Main ─────────────────────────────────────────────────────────────── */
int main(void) {
    setlocale(LC_ALL,"");
    hid_init();

    memset(&ms,0,sizeof ms);
    memset(&ks,0,sizeof ks);
    UIState ui={.tab=TAB_MACROS,.macro_sel=0,.layer=0,.kmap_row=0,.kmap_col=0};

    initscr(); start_color(); use_default_colors();
    cbreak(); noecho(); keypad(stdscr,TRUE); curs_set(0); set_escdelay(25);

    init_pair(CP_TITLE,   COLOR_CYAN,    -1);
    init_pair(CP_SEL,     COLOR_BLACK,   COLOR_CYAN);
    init_pair(CP_DIRTY,   COLOR_YELLOW,  -1);
    init_pair(CP_LAYER_KC,COLOR_BLUE,    -1);
    init_pair(CP_MACRO_KC,COLOR_GREEN,   -1);
    init_pair(CP_FKEY,    COLOR_BLACK,   COLOR_WHITE);
    init_pair(CP_FKEY_BG, COLOR_WHITE,   COLOR_BLUE);
    init_pair(CP_DOWN,    COLOR_RED,     -1);
    init_pair(CP_UP,      COLOR_CYAN,    -1);
    init_pair(CP_DELAY,   COLOR_YELLOW,  -1);

    int layers=load_macros(&ms,&ui);
    if(layers>0) ks.layers=layers;

    int running=1;
    while(running){
        erase();
        draw_title_bar(&ui);
        if(ui.tab==TAB_MACROS) draw_macro_pane(&ms,&ui);
        else                   draw_keymap_pane(&ks,&ui);
        draw_status(&ui);
        draw_fkey_bar(&ui);
        refresh();

        int ch=getch();
        ui.status[0]='\0'; ui.status_err=0;

        /* global */
        if(ch==KEY_F(10)||ch=='q'){running=0;continue;}
        if(ch==KEY_F(1)){draw_help(ui.tab);continue;}
        if(ch==KEY_F(9)||ch=='r'){
            kmap_dev_close();
            int rl=load_macros(&ms,&ui);
            if(rl>0) ks.layers=rl;
            if(ui.tab==TAB_KEYMAP){ks.loaded=0;load_keymap(&ks,&ui);}
            continue;
        }
        if(ch==KEY_F(6)||ch=='\t'){
            Tab prev=ui.tab;
            ui.tab=(ui.tab==TAB_MACROS)?TAB_KEYMAP:TAB_MACROS;
            if(prev==TAB_KEYMAP) kmap_dev_close();
            if(ui.tab==TAB_KEYMAP&&!ks.loaded) load_keymap(&ks,&ui);
            continue;
        }

        if(ui.tab==TAB_MACROS){
            if(ch==KEY_UP  &&ui.macro_sel>0)           ui.macro_sel--;
            else if(ch==KEY_DOWN&&ui.macro_sel<ms.count-1) ui.macro_sel++;
            else if(ch==KEY_F(2)||ch=='e'){
                char err[256];
                if(edit_in_editor(&ms.macros[ui.macro_sel],err,sizeof err)==0){
                    ms.dirty=1; macro_update_cache(&ms);
                    snprintf(ui.status,sizeof ui.status,
                        "M%02d updated — press F5 to write",ui.macro_sel);
                } else {
                    snprintf(ui.status,sizeof ui.status,"Edit: %.240s",err);
                    ui.status_err=1;
                }
            }
            else if(ch==KEY_F(3)||ch=='d'){
                ms.macros[ui.macro_sel].count=0; ms.dirty=1; macro_update_cache(&ms);
                snprintf(ui.status,sizeof ui.status,
                    "M%02d cleared — press F5 to write",ui.macro_sel);
            }
            else if(ch==KEY_F(5)||ch=='w') do_write_macros(&ms,&ui);
        } else {
            /* v: toggle ASCII / grid view */
            if(ch=='v'){
                ui.kmap_view=!ui.kmap_view;
                /* clamp col: ASCII view uses col 0-4, grid uses 0-4 (same) */
                continue;
            }

            /* keymap navigation */
            int col_max = (ui.kmap_view==0) ? 4 : KB_COLS-1;
            /* in ASCII view col 4 = encoder clicks (rows 0-2 only) */
            if(ch==KEY_UP){
                if(ui.kmap_row>0) ui.kmap_row--;
                if(ui.kmap_col==4&&ui.kmap_row>2) ui.kmap_row=2;
            } else if(ch==KEY_DOWN){
                int row_max=(ui.kmap_col==4)?2:KB_ROWS-1;
                if(ui.kmap_row<row_max) ui.kmap_row++;
            } else if(ch==KEY_LEFT){
                if(ui.kmap_col>0) ui.kmap_col--;
            } else if(ch==KEY_RIGHT){
                if(ui.kmap_col<col_max){
                    ui.kmap_col++;
                    if(ui.kmap_col==4&&ui.kmap_row>2) ui.kmap_row=2;
                }
            } else if(ch==KEY_F(5)||ch=='[')
                ui.layer=(ui.layer-1+ks.layers)%ks.layers;
            else if(ch==KEY_F(7)||ch==']')
                ui.layer=(ui.layer+1)%ks.layers;
            else if(ch==KEY_F(2)||ch=='\n'||ch=='\r'||ch==KEY_ENTER||ch=='e'){
                char name[32],prompt[80],result[64];
                kc16_name(ks.keys[ui.layer][ui.kmap_row][ui.kmap_col],name,sizeof name);
                snprintf(prompt,sizeof prompt,"  Edit [L%d R%d C%d] (%s): ",
                    ui.layer,ui.kmap_row,ui.kmap_col,name);
                if(prompt_input(prompt,name,result,sizeof result)){
                    int kc=parse_kc16(result);
                    if(kc<0){
                        snprintf(ui.status,sizeof ui.status,"Unknown keycode: %s",result);
                        ui.status_err=1;
                    } else {
                        ks.keys[ui.layer][ui.kmap_row][ui.kmap_col]=(uint16_t)kc;
                        char err[256]; hid_device *dev=kmap_dev_get(err,sizeof err);
                        if(!dev){snprintf(ui.status,sizeof ui.status,"%s",err);ui.status_err=1;}
                        else {
                            if(keymap_set_key(dev,ui.layer,ui.kmap_row,ui.kmap_col,(uint16_t)kc,err,sizeof err)<0)
                                kmap_dev_close();
                            char kn[32]; kc16_name((uint16_t)kc,kn,sizeof kn);
                            snprintf(ui.status,sizeof ui.status,"[L%d R%d C%d] = %s",
                                ui.layer,ui.kmap_row,ui.kmap_col,kn);
                        }
                    }
                }
            }
            else if(ch==KEY_F(3)||ch=='d'){
                uint16_t kc=0x0001;
                ks.keys[ui.layer][ui.kmap_row][ui.kmap_col]=kc;
                char err[256]; hid_device *dev=kmap_dev_get(err,sizeof err);
                if(dev){
                    if(keymap_set_key(dev,ui.layer,ui.kmap_row,ui.kmap_col,kc,err,sizeof err)<0)
                        kmap_dev_close();
                    snprintf(ui.status,sizeof ui.status,"[L%d R%d C%d] > KC_TRNS",
                        ui.layer,ui.kmap_row,ui.kmap_col);
                } else {snprintf(ui.status,sizeof ui.status,"%s",err);ui.status_err=1;}
            }
            else if(ch=='c'||ch=='x'){
                /* encoder CW/CCW edit — determine encoder index */
                int cw=(ch=='c')?1:0;
                /* if cursor is on col 4 (encoder click row), infer encoder from row */
                int ei=-1;
                if(ui.kmap_col==4) ei=ui.kmap_row; /* 0=E1,1=E2,2=E3 */
                if(ei<0){
                    /* prompt for encoder number */
                    char sel_res[4];
                    if(!prompt_input("  Encoder (1/2/3): ","",sel_res,sizeof sel_res)) goto enc_done;
                    ei=atoi(sel_res)-1;
                    if(ei<0||ei>2){
                        snprintf(ui.status,sizeof ui.status,"Encoder must be 1, 2, or 3");
                        ui.status_err=1; goto enc_done;
                    }
                }
                {
                    char name[32],prompt[80],result[64];
                    kc16_name(ks.enc[ui.layer][ei][cw],name,sizeof name);
                    snprintf(prompt,sizeof prompt,"  E%d %s L%d (%s): ",
                        ei+1,cw?"CW":"CCW",ui.layer,name);
                    if(prompt_input(prompt,name,result,sizeof result)){
                        int kc=parse_kc16(result);
                        if(kc<0){
                            snprintf(ui.status,sizeof ui.status,"Unknown keycode: %s",result);
                            ui.status_err=1;
                        } else {
                            ks.enc[ui.layer][ei][cw]=(uint16_t)kc;
                            char err[256]; hid_device *dev=kmap_dev_get(err,sizeof err);
                            if(!dev){snprintf(ui.status,sizeof ui.status,"%s",err);ui.status_err=1;}
                            else {
                                if(encoder_set(dev,ui.layer,ei,cw,(uint16_t)kc,err,sizeof err)<0)
                                    kmap_dev_close();
                                char kn[32]; kc16_name((uint16_t)kc,kn,sizeof kn);
                                snprintf(ui.status,sizeof ui.status,"E%d %s L%d = %s",
                                    ei+1,cw?"CW":"CCW",ui.layer,kn);
                            }
                        }
                    }
                }
                enc_done:;
            }
        }
    }

    kmap_dev_close();
    endwin();
    hid_exit();
    return 0;
}
