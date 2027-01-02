// SPDX-License-Identifier: BSD-2-Clause-Patent
// Temporary TB378FC DIAG observer. Only feature negotiation, NPA Log lookup
// and formatted reads. Never enable logging, send masks or dump packet data.
enum { tbControl=3, tbData=4, tbCommand=5, tbMaxReads=32 };
static struct TbDiag {
    uint32_t failed, attempts, ctrl, cmd, token, seen, reads, matches, round, pending, phase, sent, retries;
    uint64_t deadline, due;
    int registered, features, stopped;
} tb;
static unsigned tbEpoch;
void tb_diag_power(int awake);
void tb_diag_power(int awake) {
    if (awake) {
        if (__atomic_load_n(&tbEpoch,__ATOMIC_ACQUIRE)&1) __atomic_add_fetch(&tbEpoch,1u,__ATOMIC_RELEASE);
    }
    else __atomic_fetch_or(&tbEpoch,1u,__ATOMIC_RELEASE);
}
static unsigned tbPhase(void) {return __atomic_load_n(&tbEpoch,__ATOMIC_ACQUIRE);}
static uint32_t tb16(const uint8_t *p) {return p[0] | ((uint32_t)p[1]<<8);}
static uint32_t tb32(const uint8_t *p) {return tb16(p) | (tb16(p+2)<<16);}
static void tbStop(unsigned why) {
    if (!tb.stopped) IOLog("TBnpa stop=%u pending=%u reads=%u matched=%u\n",why,tb.pending,tb.reads,tb.matches);
    tb.stopped=1;
}
static void tbReset(void) {tb=(struct TbDiag){0};}
static int tbPrefix(const uint8_t *p, uint32_t n, const char *s) {
    while (*s) {if (!n || *p++!=(uint8_t)*s++) return 0; --n;}
    return 1;
}
static int tbFind(const uint8_t *p,uint32_t n,const char *s) {
    for (uint32_t i=0;i<n;i++) if (p[i]==(uint8_t)*s && tbPrefix(p+i,n-i,s)) return (int)i;
    return -1;
}
static void tbLine(const uint8_t *p,uint32_t n) {
    int mem=tbFind(p,n,"(client_name: \"QSH_BLE_ISLAND_MEMORY_VOTE\")")>=0;
    int mode=tbFind(p,n,"(client_name: \"QSH_BLE_ISLAND_MODE\")")>=0;
    int core=tbFind(p,n,"(client_name: \"core llc mgr\")")>=0;
    if (mem+mode+core!=1 || tbFind(p,n,"npa_issue_")<0 ||
        tbFind(p,n,core?"(resource_name: \"/uSleep/core/drivers\")":"(resource_name: \"/core/uSleep\")")<0) return;
    int off=tbFind(p,n,"(request: ");
    if (off<0) return;
    uint32_t i=(uint32_t)off+10,start=i,v=0;
    for (;i<n && p[i]>='0' && p[i]<='9';++i) {
        unsigned d=p[i]-'0';
        if (v>(UINT32_MAX-d)/10u) return;
        v=v*10u+d;
    }
    if (i==start || i>=n || p[i]!=')') return;
    // Only allow a numeric timestamp prefix, never forward arbitrary text.
    char stamp[25]={0};
    for (i=0;i<n && i<24 && p[i]>='0' && p[i]<='9';i++) stamp[i]=(char)p[i];
    ++tb.matches;
    if (tb.matches<=60) IOLog("TBnpa event round=%u seq=%u client=%s value=%#x tick=%s\n",
        tb.round,tb.matches,mem?"BLE_MEMORY":mode?"BLE_MODE":"CORE_LLC",v,stamp[0]?stamp:"unknown");
}
static void tbReply(const uint8_t *p,uint32_t n) {
    if (!tb.pending || tb.stopped) return;
    if (n>=5 && p[0]==0x7e && p[1]==1 && tb16(p+2)==n-5 && p[n-1]==0x7e) {p+=4;n-=5;}
    if (n<12 || p[0]!=0x4b || p[1]!=77 || tb16(p+2)!=(0x500u|tb.pending)) {tbStop(1);return;}
    uint32_t arg=tb32(p+4),len=tb32(p+8);
    if (tb.pending==1) {
        if (n!=12 || !arg || len) {tbStop(2);return;}
        tb.token=arg;
        IOLog("TBnpa NPA Log opened\n");
    } else {
        if (len>1024 || len>n-12 || n>1036 || arg!=0) {tbStop(3);return;}
        ++tb.reads;
        uint32_t start=0;
        for (uint32_t i=0;i<=len;i++) {
            if (i==len || p[12+i]=='\n' || !p[12+i]) {
                if (i>start) tbLine(p+12+start,i-start);
                start=i+1;
            }
        }
        if (!len || tb.reads>=tbMaxReads) {
            IOLog("TBnpa batch=%u reads=%u matched=%u limit=%u\n",tb.round,tb.reads,tb.matches,len!=0);
            tb.due=tb.round==1?sm8750_adsp_now_ms()+20000:UINT64_MAX;
            ++tb.round;tb.reads=0;
        }
    }
    tb.pending=0;
}
static void tbReceive(void *ctx,QcomQrtr *q,uint32_t port,uint32_t node,uint32_t from,
                      const uint8_t *p,uint32_t left) {
    (void)ctx;
    if (tb.stopped || !q->hello_received || node!=q->remote_node || !from || !p) return;
    if (port==tbCommand) {if (from==tb.cmd) tbReply(p,left);return;}
    if (port!=tbControl || (tb.ctrl && from!=tb.ctrl)) return;
    while (left>=8) {
        uint32_t type=tb32(p),n=tb32(p+4);
        p+=8;left-=8;
        if (n>left) {tbStop(4);return;}
        if (type<32 && !(tb.seen&(1u<<type))) {
            IOLog("TBnpa ctrl type=%u bytes=%u\n",type,n);
            tb.seen|=1u<<type;
        }
        if (type==8 && n>=6 && tb32(p)==n-4) {
            tb.ctrl=from;
            tb.features=(p[4]&0x51)==0x51 && (p[5]&0x20)!=0;
            IOLog("TBnpa features=%#x supported=%d\n",tb16(p+4),tb.features);
        }
        if (type==1 && n>=20 && tb32(p)==1 && tb16(p+4)==255 &&
            tb16(p+6)==77 && n==12u+8u*tb16(p+8)) {
            for (uint32_t i=12;i<n;i+=8) {
                if (tb16(p+i)==0x500 && tb16(p+i+2)==0x50f) {
                    IOLog("TBnpa ULog registration confirmed\n");
                    tb.registered=1;
                }
            }
        }
        p+=n;left-=n;
    }
}
// Called on existing router events only, with the QRTR lock held.
static void tbStep(QcomQrtr *q) {
    unsigned epoch=tbPhase();
    if (!q->hello_received || tb.stopped || (epoch&1)) return;
    uint64_t now=sm8750_adsp_now_ms();
    uint32_t cmd=0;
    for (unsigned i=0;i<q->remote_count;i++)
        if (q->remote[i].service==4097 && q->remote[i].instance==65 && q->remote[i].node==q->remote_node)
            cmd=q->remote[i].port;
    if (tb.cmd && cmd!=tb.cmd) {tbStop(5);return;}
    if (!tb.cmd && cmd) {
        tb.cmd=cmd;
        tb.round=1;
        IOLog("TBnpa command online\n");
    }
    if (tb.failed && cmd && tb.attempts<2) {
        unsigned retry=tb.failed;
        tb.failed=0;
        ++tb.attempts;
        if (retry&1) tb_diag_announce(q,64);
        if (retry&2) tb_diag_announce(q,66);
    }
    if (tb.pending) {
        if (now>=tb.deadline || tb.phase!=epoch) tbStop(6);
        return;
    }
    if (tb.phase!=epoch) {
        tb.phase=epoch;
        tb.reads=0;
        tb.due=0;
        tb.round=3;
    }
    if (now<tb.due || !tb.features) return;
    if (!tb.sent) {
        // Feature exchange, separate command replies, AP framing and QRTR.
        static const uint8_t caps[]={8,0,0,0,7,0,0,0,3,0,0,0,0x51,0x20,0};
        if (qcom_qrtr_send_data(q,tbControl,q->remote_node,tb.ctrl,caps,sizeof caps)) {
            if (++tb.retries>=3) tbStop(7);
            tb.due=now+50;
            return;
        }
        tb.sent=1;
        IOLog("TBnpa capabilities queued\n");
        return;
    }
    if (!tb.registered || !cmd || epoch!=tbPhase()) return;
    uint8_t msg[32]={0x4b,77,1,5,'N','P','A',' ','L','o','g',0};
    uint32_t size=sizeof msg;
    if (tb.token) {
        msg[2]=5;
        for (unsigned i=0;i<4;i++) msg[4+i]=(uint8_t)(tb.token>>(8*i));
        for (unsigned i=8;i<12;i++) msg[i]=0; // formatted text
        size=12;
    }
    if (qcom_qrtr_send_data(q,tbCommand,q->remote_node,cmd,msg,size)) {tbStop(8);return;}
    tb.pending=msg[2];
    tb.deadline=now+2000;
}
