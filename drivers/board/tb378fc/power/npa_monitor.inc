// SPDX-License-Identifier: BSD-2-Clause-Patent
// Temporary TB378FC DIAG observer. Only feature negotiation, NPA Log lookup
// and formatted reads. Never enable logging, send masks or dump packet data.
enum { tbControl=3, tbData=4, tbCommand=5, tbMaxReads=64, tbVersion=256 };
static struct TbDiag {
    uint32_t packets, failed, attempts, ctrl, cmd, token, seen, reads, matches, round, pending, phase, sent, retries;
    uint64_t deadline, due, idDeadline;
    uint32_t bad, unrouted, data, commandRx, dataRx, rejected, empty;
    unsigned offerId, root, ids, replies;
    struct {uint8_t name[30], len, queued, root;} id[8];
    struct TbStats {unsigned bytes,lines,npa,resources,ble,core,targets,events,invalid,other,overflow;} stats;
    uint8_t line[1024];
    unsigned used,dropping;
    int verified, registered, features, stopped;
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
static int tbHex(uint8_t c) {
    return (c>='0' && c<='9') || (c>='A' && c<='F') || (c>='a' && c<='f');
}
static void tbLine(const uint8_t *p,uint32_t n) {
    if (!n) return;
    ++tb.stats.lines;
    int op=tbFind(p,n,"npa_");
    if (op>=0) ++tb.stats.npa;
    if (tbFind(p,n,"/core/uSleep")>=0 || tbFind(p,n,"/uSleep/core/drivers")>=0) ++tb.stats.resources;
    if (tbFind(p,n,"QSH_BLE")>=0) ++tb.stats.ble;
    if (tbFind(p,n,"core llc mgr")>=0) ++tb.stats.core;
    int mem=tbFind(p,n,"(client_name: \"QSH_BLE_ISLAND_MEMORY_VOTE\")")>=0;
    int mode=tbFind(p,n,"(client_name: \"QSH_BLE_ISLAND_MODE\")")>=0;
    int core=tbFind(p,n,"(client_name: \"core llc mgr\")")>=0;
    if (!mem && !mode && !core) return;
    ++tb.stats.targets;
    if (op<0 || mem+mode+core!=1 || tbFind(p+op+4,n-op-4,"npa_")>=0 ||
        tbFind(p,n,core?"(resource_name: \"/uSleep/core/drivers\")":"(resource_name: \"/core/uSleep\")")<0) {
        ++tb.stats.invalid;return;
    }
    const char *action=NULL;
    const uint8_t *a=p+op;
    unsigned left=n-op;
    int scalar=0;
    if (tbPrefix(a,left,"npa_complete_request ")) action="complete";
    else if (tbPrefix(a,left,"npa_cancel_request ")) action="cancel";
    else if (tbPrefix(a,left,"npa_destroy_client "))
        action=op>=4 && tbPrefix(a-4,4,"end ")?"destroy_end":"destroy";
    else if (tbPrefix(a,left,"npa_create_sync_client ") || tbPrefix(a,left,"npa_create_async_client ")) {
        if (op>=7 && tbPrefix(a-7,7,"FAILED ")) return;
        action=op>=4 && tbPrefix(a-4,4,"end ")?"created":"create";
    } else if ((tbPrefix(a,left,"npa_issue_") || tbPrefix(a,left,"npa_batch_")) &&
               tbFind(a,left,"_request")>=0) {
        int batch=tbPrefix(a,left,"npa_batch_");
        scalar=tbFind(a,left,"_vector_request")<0;
        action=scalar?(batch?"batch":"issue"):(batch?"batch_vector":"vector");
    } else {++tb.stats.other;return;}
    uint32_t v=0;
    if (scalar) {
        int off=tbFind(p,n,"(request: ");
        if (off<0) {++tb.stats.invalid;return;}
        unsigned i=(unsigned)off+10,start=i;
        for (;i<n && p[i]>='0' && p[i]<='9';++i) {
            unsigned d=p[i]-'0';
            if (v>(UINT32_MAX-d)/10u) {++tb.stats.invalid;return;}
            v=v*10u+d;
        }
        if (i==start || i>=n || p[i]!=')') {++tb.stats.invalid;return;}
    }
    char stamp[24]={0};
    unsigned i=0;
    int hex=tbPrefix(p,n,"0x");
    if (hex) i=2;
    while (i<n && i<sizeof stamp-1 && (hex?tbHex(p[i]):(p[i]>='0' && p[i]<='9'))) ++i;
    if (i>(hex?2u:0u) && i<n && p[i]==':')
        for (unsigned j=0;j<i;++j) stamp[j]=(char)p[j];
    ++tb.matches;
    if (++tb.stats.events<=60) {
        const char *client=mem?"BLE_MEMORY":mode?"BLE_MODE":"CORE_LLC";
        if (scalar) IOLog("TBnpa event round=%u seq=%u client=%s op=%s value=%#x tick=%s\n",
            tb.round,tb.matches,client,action,v,stamp[0]?stamp:"unknown");
        else IOLog("TBnpa event round=%u seq=%u client=%s op=%s tick=%s\n",
            tb.round,tb.matches,client,action,stamp[0]?stamp:"unknown");
    }
}
static void tbText(const uint8_t *p,unsigned len) {
    tb.stats.bytes+=len;
    for (unsigned i=0;i<len;++i) {
        if (!p[i] || p[i]=='\n' || p[i]=='\r') {
            if (!tb.dropping) tbLine(tb.line,tb.used);
            tb.used=tb.dropping=0;
        } else if (!tb.dropping) {
            if (tb.used<sizeof tb.line) tb.line[tb.used++]=p[i];
            else {++tb.stats.overflow;tb.dropping=1;tb.used=0;}
        }
    }
}
static void tbSummary(void) {
    if (!tb.dropping && tb.used && tb.line[tb.used-1]==')') {
        tbLine(tb.line,tb.used);tb.used=0;
    }
    IOLog("TBnpa parse round=%u bytes=%u lines=%u npa=%u resources=%u ble=%u core=%u targets=%u events=%u invalid=%u other=%u overflow=%u tail=%u\n",
        tb.round,tb.stats.bytes,tb.stats.lines,tb.stats.npa,tb.stats.resources,tb.stats.ble,tb.stats.core,
        tb.stats.targets,tb.stats.events,tb.stats.invalid,tb.stats.other,tb.stats.overflow,tb.used);
    tb.stats=(struct TbStats){0};
    tb.used=tb.dropping=0;
}
static void tbReply(const uint8_t *p,uint32_t n) {
    if (!tb.pending || tb.stopped) return;
    if (n>=5 && p[0]==0x7e && p[1]==1 && tb16(p+2)==n-5 && p[n-1]==0x7e) {p+=4;n-=5;}
    if (n<12 || p[0]!=0x4b || p[1]!=77 || tb16(p+2)!=(0x500u|(tb.pending&255u))) {tbStop(1);return;}
    uint32_t arg=tb32(p+4),len=tb32(p+8);
    if (tb.pending==tbVersion) {
        if (n!=12 || arg!=1 || len!=0) {tbStop(10);return;}
        tb.verified=1;
        IOLog("TBnpa version confirmed 1.0\n");
    } else if (tb.pending==1) {
        if (n!=12 || !arg || len) {IOLog("TBnpa open status=%u bytes=%u\n",len,n);tbStop(2);return;}
        tb.token=arg;
        IOLog("TBnpa NPA Log opened\n");
    } else {
        if (len>1024 || len>n-12 || n>1036 || arg!=0) {IOLog("TBnpa read status=%u bytes=%u\n",arg,n);tbStop(3);return;}
        ++tb.reads;
        tbText(p+12,len);
        if (!len || tb.reads>=tbMaxReads) {
            tbSummary();
            IOLog("TBnpa batch=%u reads=%u matched=%u limit=%u\n",tb.round,tb.reads,tb.matches,len!=0);
            tb.due=tb.round==1?sm8750_adsp_now_ms()+20000:UINT64_MAX;
            ++tb.round;tb.reads=0;
        }
    }
    tb.pending=0;
}
// Accept a complete ULog reply only at a frame boundary. The data route
// also carries unrelated DIAG streams. Do not print or persist their bytes.
static int tbExpected(const uint8_t *p,unsigned n) {
    return n>=4 && p[0]==0x4b && p[1]==77 && tb16(p+2)==(0x500u|(tb.pending&255u));
}
static void tbFrames(unsigned port,const uint8_t *p,unsigned n) {
    if (!tb.pending || !n) return;
    if (tb.packets++<4)
        IOLog("TBnpa rx port=%u bytes=%u wrapper=%u\n",port,n,p[0]==0x7e);
    if (n>=5 && p[0]==0x7e && p[1]==1) {
        while (n>=5 && p[0]==0x7e && p[1]==1) {
            unsigned sz=tb16(p+2);
            if (sz>n-5 || p[4+sz]!=0x7e) return;
            if (tbExpected(p+4,sz)) {tbReply(p+4,sz);return;}
            n-=sz+5;p+=sz+5;
        }
        return;
    }
    if (tbExpected(p,n) && (n==12 || (tb.pending==5 && n>=12 && n<=1036)) &&
        !(p[n-1]==0x7e && n>=15)) {tbReply(p,n);return;}
    if (n<7 || p[n-1]!=0x7e) return;
    // Legacy HDLC. Check the X.25 FCS before interpreting a payload.
    static uint8_t frame[1038];
    unsigned used=0,escape=0;
    uint16_t crc=0xffff;
    for (unsigned i=0;i<n;i++) {
        uint8_t b=p[i];
        if (b==0x7e) {
            if (!escape && used>=6 && crc==0xf0b8 && tbExpected(frame,used-2)) {
                tbReply(frame,used-2);return;
            }
            escape=used=0;crc=0xffff;continue;
        }
        if (used==sizeof frame) return;
        if (escape) {b^=0x20;escape=0;}
        else if (b==0x7d) {escape=1;continue;}
        frame[used++]=b;
        crc^=b;
        for (unsigned bit=0;bit<8;bit++) crc=(uint16_t)((crc>>1)^((crc&1)?0x8408:0));
    }
}
// DIAG ID v1 only. ID 1 belongs to the AP. Names stay on the control channel.
static void tbRequestId(const uint8_t *p,uint32_t n) {
    if (!tb.offerId || !tb.sent || n<13 || n>38 || tb32(p)!=1) {
        IOLog("TBnpa ID unsupported bytes=%u v1=%u\n",n,(unsigned)(n>=4 && tb32(p)==1));
        tbStop(11);return;
    }
    p+=8;n-=8;
    unsigned len=0;
    while (len<n && p[len]) {
        if (p[len]<32 || p[len]>126) {tbStop(12);return;}
        ++len;
    }
    if (len<4 || len==n) {tbStop(12);return;}
    unsigned i=0;
    for (;i<tb.ids;++i) {
        if (tb.id[i].len!=len) continue;
        unsigned j=0;
        while (j<len && tb.id[i].name[j]==p[j]) ++j;
        if (j==len) break;
    }
    if (i==8) {tbStop(13);return;}
    if (i==tb.ids) {
        ++tb.ids;
        for (unsigned j=0;j<len;++j) tb.id[i].name[j]=p[j];
        tb.id[i].len=(uint8_t)len;
        tb.id[i].root=tbFind(p,len,"root")>=0;
    }
    tb.id[i].queued=1;
}
static void tbSendIds(QcomQrtr *q) {
    for (unsigned i=0;i<tb.ids;++i) {
        if (!tb.id[i].queued) continue;
        if (tb.replies>=16) {tbStop(14);return;}
        uint8_t reply[46]={33};
        reply[4]=(uint8_t)(9+tb.id[i].len);
        reply[8]=1;
        reply[12]=(uint8_t)(2+i);
        for (unsigned j=0;j<tb.id[i].len;++j) reply[16+j]=tb.id[i].name[j];
        if (qcom_qrtr_send_data(q,tbControl,q->remote_node,tb.ctrl,reply,8u+reply[4])) {tbStop(15);return;}
        tb.id[i].queued=0;
        ++tb.replies;
        if (tb.id[i].root) tb.root=2+i;
        IOLog("TBnpa ID queued id=%u root=%u\n",2+i,(unsigned)tb.id[i].root);
    }
}
static void tbRoutes(QcomQrtr *q) {
    IOLog("TBnpa routes data=%u bad=%u unrouted=%u cmdRx=%u dataRx=%u rejected=%u empty=%u\n",
        q->rx_data-tb.data,q->rx_bad-tb.bad,q->rx_unrouted-tb.unrouted,
        tb.commandRx,tb.dataRx,tb.rejected,tb.empty);
}
static void tbReceive(void *ctx,QcomQrtr *q,uint32_t port,uint32_t node,uint32_t from,
                      const uint8_t *p,uint32_t left) {
    (void)ctx;
    if (tb.pending && (port==tbCommand || port==tbData)) {
        if (port==tbCommand) ++tb.commandRx; else ++tb.dataRx;
        if (!left) ++tb.empty;
        if (node!=q->remote_node || !from || (port==tbCommand && from!=tb.cmd)) ++tb.rejected;
    }
    if (tb.stopped || !q->hello_received || node!=q->remote_node || !from || !p) return;
    if (port==tbCommand || port==tbData) {
        if (port==tbData || from==tb.cmd) tbFrames(port,p,left);
        else if (tb.pending && tb.packets++<4) IOLog("TBnpa unmatched command source\n");
        return;
    }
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
            if (!tb.sent) tb.offerId=(p[5]&0x80)!=0;
            tb.features=(p[4]&0x51)==0x51 && (p[5]&0x20)!=0;
            IOLog("TBnpa features=%#x supported=%d\n",tb16(p+4),tb.features);
        }
        if (type==33) {
            tbRequestId(p,n);
            if (tb.stopped) return;
        }
        if (type==1 && n>=20 && tb32(p)==1 && tb16(p+4)==255 &&
            tb16(p+6)==77 && n==12u+8u*tb16(p+8)) {
            for (uint32_t i=12;i<n;i+=8) {
                if (tb16(p+i)==0x500 && tb16(p+i+2)==0x50f) {
                    IOLog("TBnpa ULog registration confirmed\n");
                    if (!tb.registered) tb.due=sm8750_adsp_now_ms()+12000;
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
    if (tb.sent && tb.offerId) {
        tbSendIds(q);
        if (tb.stopped) return;
        if (!tb.root && now>=tb.idDeadline) {
            IOLog("TBnpa ID timeout ids=%u registered=%d\n",tb.ids,tb.registered);
            tbStop(16);return;
        }
    }
    if (tb.pending) {
        if (now>=tb.deadline || tb.phase!=epoch) {tbRoutes(q);tbStop(6);}
        return;
    }
    if (tb.phase!=epoch) {
        if (tb.reads) tbSummary();
        tb.phase=epoch;
        IOLog("TBnpa resume epoch=%u ms=%llu\n",epoch,(unsigned long long)now);
        tb.reads=0;
        tb.due=0;
        tb.round=3;
    }
    if (!tb.features) return;
    if (!tb.sent) {
        // Feature exchange, separate command replies, AP framing and QRTR.
        uint8_t caps[]={8,0,0,0,7,0,0,0,3,0,0,0,0x51,0x20,0};
        if (tb.offerId) caps[13]|=0x80;
        if (qcom_qrtr_send_data(q,tbControl,q->remote_node,tb.ctrl,caps,sizeof caps)) {
            if (++tb.retries>=3) tbStop(7);
            tb.due=now+50;
            return;
        }
        tb.sent=1;
        tb.idDeadline=now+18000;
        IOLog("TBnpa ID negotiated=%u\n",tb.offerId);
        IOLog("TBnpa capabilities queued\n");
        return;
    }
    if (tb.offerId && !tb.root) return;
    if (now<tb.due || !tb.registered || !cmd || epoch!=tbPhase()) return;
    uint8_t msg[32]={0x4b,77,1,5,'N','P','A',' ','L','o','g',0};
    uint32_t size=sizeof msg;
    if (!tb.verified) {
        msg[2]=0;
        size=4;
    } else if (tb.token) {
        msg[2]=5;
        for (unsigned i=0;i<4;i++) msg[4+i]=(uint8_t)(tb.token>>(8*i));
        for (unsigned i=8;i<12;i++) msg[i]=0; // formatted text
        size=12;
    }
    if (qcom_qrtr_send_data(q,tbCommand,q->remote_node,cmd,msg,size)) {tbStop(8);return;}
    tb.data=q->rx_data;tb.bad=q->rx_bad;tb.unrouted=q->rx_unrouted;
    tb.commandRx=tb.dataRx=tb.rejected=tb.empty=0;
    tb.pending=msg[2]?msg[2]:tbVersion;
    tb.deadline=now+10000;
    if (!tb.verified) IOLog("TBnpa version queued\n");
    else if (!tb.token) IOLog("TBnpa delayed open ms=%llu\n",(unsigned long long)now);
}
