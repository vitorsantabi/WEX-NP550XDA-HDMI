// Experimental fixed HDMI on the NP550 TGL TC1 PHY. Hardware coordinates and
// DKL fields follow Linux v6.12 intel_dkl_phy_regs.h/intel_dpll_mgr.c and
// the existing TGLTypeCPort resolver. Admission and all power references
// belong to the caller; these transactions never touch another TC port.
#ifndef KERN_TGL_DDI3_HDMI_HPP
#define KERN_TGL_DDI3_HDMI_HPP
#include "kern_display13_tc_clock.hpp"
#include "kern_tgl_port_map.hpp"
namespace TGLDDI3HDMI {
using TMDSClock=Display13TC::TMDSClock;
struct Port {
    static constexpr uint32_t DDI=3,PHY=0x168000,PLL=0x46030,HIP=0x1010a0,HIPShift=0;
    static constexpr uint32_t Buffer=0x64300,Clock=0x4610c,Gate=0x164280,GateBit=1U<<12;
};
struct PHY {
    // One bank transaction under the same IRQ-safe HIP lock as native DKL
    // accesses. Restore the complete sampled HIP word before releasing it.
    template<class IO> static bool access(IO &io,uint32_t internal,uint32_t mask,uint32_t &value,bool write) {
        const auto reg=Port::PHY+(internal&0xfff);
        if(internal>0x2fff || (internal&3) || !io.powerHeld() || !io.readable(Port::HIP) || !io.readable(reg))return false;
        const auto irq=io.lock();const auto prior=io.read(Port::HIP);bool changed=false,ok=prior!=UINT32_MAX;
        if(ok) {
            const auto bank=(prior&~(15U<<Port::HIPShift))|(((internal>>12)&15U)<<Port::HIPShift);
            changed=bank!=prior;if(changed)io.write(Port::HIP,bank);
            ok=io.read(Port::HIP)==bank;
            if(ok) {
                const auto old=io.read(reg);ok=old!=UINT32_MAX;
                if(ok && write) {
                    const auto desired=(old&~mask)|(value&mask);io.write(reg,desired);
                    ok=io.read(reg)==desired;value=desired;
                } else if(ok)value=old;
            }
            if(changed) {
                io.write(Port::HIP,prior);
                if(io.read(Port::HIP)!=prior){ok=false;io.bankFault();}
            }
        }
        io.unlock(irq);return ok;
    }
};
struct Signal {
    // Linux's DKL HDMI electrical preset, with an explicit experimental HDMI
    // loadgen policy for this board. Do not inherit DP's default 0/0 loadgen.
    // Each lane group carries two TMDS channels (X2); no USB pair is retained.
    template<class IO> static bool program(IO &io,uint32_t preset=UINT32_MAX) {
        if(!io.powerHeld() || !io.owned(Port::DDI) || !io.quiescent(Port::DDI))return false;
        if(preset==UINT32_MAX)preset=9;if(preset>=10)return false;
        const uint32_t swing[]={7,6,4,2,0,0,0,0,0,0},de[]={0,0,0,0,0,5,6,7,8,10};
        for(unsigned group=0;group<2;++group) {
            const auto base=0x1000*group;uint32_t mode=0x80,wake=0,reset=0;
            // Exact donor setPhyClockGating(false) clears bits5:1. Apply
            // that ungating while idle together with X2, preserving bit0.
            if(!PHY::access(io,base+0xa0,0xfe,mode,true) ||
               !PHY::access(io,base+0xd00,UINT32_MAX,wake,true) ||
               !PHY::access(io,base+0x14,0x800,reset,true))return false;
            for(unsigned tx=0;tx<2;++tx) {
                uint32_t coeff=swing[preset]|(de[preset]<<8);
                if(!PHY::access(io,base+0x2c0+4*tx,0x3ff07,coeff,true))return false;
            }
            uint32_t load=group?0x78:0x40;
            if(!PHY::access(io,base+0x2c8,0x7c,load,true))return false;
        }
        return true;
    }
};
struct Clock {
    static constexpr uint32_t Enable=1U<<31,Locked=1U<<30,Power=1U<<27,Powered=1U<<26;
    static uint32_t reference(uint32_t code){return code==0?24000:code==1?19200:code==2?38400:0;}
    // Native ClockParams uses the donor's 19.2MHz solver for DSSM code2;
    // recover its pixel rate first, then encode the actual 38.4MHz TGL PLL.
    static TMDSClock calculate(const uint32_t *params,uint32_t code) {
        return TMDSClock::calculate(TMDSClock::nativeRate(params,code),reference(code));
    }
    static bool validFia(const TGLFiaPort &f) {
        // TC1 can be FIA1/index2 or modular FIA2/index0. Never take a lane
        // register from an arbitrary caller or infer topology on an unpowered read.
        const auto base=f.instance==0?0x163000U:0x16e000U;
        const auto index=0U;
        return f.instance==0 && f.index==index && f.live==base+0x8a0 && f.ready==base+0x890 &&
            f.owned==base+0x894 && f.laneSelect==base+0x8c0 && f.readyMask==(1U<<index) &&
            f.altMask==(0x60U<<(8*index)) && f.laneSelectShift==4*index && f.laneSelectMask==(15U<<(4*index));
    }
    template<class IO> static bool accessible(IO &io,const TGLFiaPort &f) {
        if(!validFia(f) || !io.powerHeld() || !io.quiescent(Port::DDI))return false;
        const uint32_t regs[]={Port::PLL,Port::Clock,Port::Gate,Port::Buffer,f.laneSelect};
        for(auto r:regs)
            if(!io.readable(r) || io.read(r)==UINT32_MAX)return false;
        return (io.read(Port::Buffer)&0x80000080U)==0x80;
    }
    template<class IO> static bool rmw(IO &io,uint32_t reg,uint32_t mask,uint32_t value) {
        const auto irq=io.lock();const auto old=io.read(reg);bool ok=old!=UINT32_MAX;
        if(ok) {
            const auto desired=(old&~mask)|(value&mask);io.write(reg,desired);
            ok=(io.read(reg)&mask)==(desired&mask);
        }
        io.unlock(irq);return ok;
    }
    template<class IO> static bool wait(IO &io,uint32_t reg,uint32_t mask,uint32_t expected) {
        for(unsigned elapsed=0;;elapsed+=10) {
            const auto value=io.read(reg);if(value==UINT32_MAX)return false;
            if((value&mask)==expected)return true;if(elapsed==1000)return false;io.delayUs(10);
        }
    }
    template<class IO> static bool lanes(IO &io,const TGLFiaPort &f,uint32_t value) {
        io.fiaLock(f.instance);const auto old=io.read(f.laneSelect);bool ok=old!=UINT32_MAX;
        if(ok) {
            const auto next=(old&~f.laneSelectMask)|(value&f.laneSelectMask);
            io.write(f.laneSelect,next);ok=io.read(f.laneSelect)==next;
        }
        io.fiaUnlock(f.instance);return ok;
    }
private:
    template<class IO> static bool stopRegisters(IO &io) {
        return rmw(io,Port::Gate,Port::GateBit,Port::GateBit) &&
            rmw(io,Port::Clock,0xf0000000,0) && rmw(io,Port::PLL,Enable,0) && wait(io,Port::PLL,Locked,0) &&
            rmw(io,Port::PLL,Power,0) && wait(io,Port::PLL,Powered,0);
    }
public:
    template<class IO> static bool disable(IO &io,const TGLFiaPort &f) {
        // A retained transaction may be stopped after HPD/ready/mode vanish.
        // Source-idle, cold/power references and exact retained identity remain mandatory.
        return accessible(io,f) && io.retainedOwned(Port::DDI) && stopRegisters(io) && lanes(io,f,0);
    }
    template<class IO> static bool enable(IO &io,const TGLFiaPort &f,const TMDSClock &plan,bool *rollbackComplete=nullptr) {
        if(rollbackComplete)*rollbackComplete=true;
        if(!plan.valid() || !accessible(io,f) || !io.owned(Port::DDI))return false;
        const uint32_t status[]={f.live,f.ready,f.owned};
        for(auto r:status)if(!io.readable(r) || io.read(r)==UINT32_MAX)return false;
        if((io.read(f.live)&f.altMask) || !(io.read(f.ready)&f.readyMask) || !(io.read(f.owned)&f.readyMask) ||
           (io.read(Port::PLL)&(Enable|Locked|Power|Powered)) || !(io.read(Port::Gate)&Port::GateBit) ||
           (io.read(Port::Clock)&0xf0000000))return false;
        const auto previous=io.read(f.laneSelect)&f.laneSelectMask;
        auto rollback=[&]() {
            const bool stopped=stopRegisters(io);
            const bool restored=stopped && lanes(io,f,previous);
            if(rollbackComplete)*rollbackComplete=restored;return false;
        };
        if(!lanes(io,f,f.laneSelectMask) || !rmw(io,Port::PLL,Power,Power) || !wait(io,Port::PLL,Powered,Powered))return rollback();
        for(const auto &word:plan.words) {
            auto value=word.value;if(!PHY::access(io,word.reg,word.mask,value,true))return rollback();
        }
        if(!rmw(io,Port::PLL,Enable,Enable) || !wait(io,Port::PLL,Locked,Locked) ||
           !rmw(io,Port::Clock,0xf0000000,0x80000000) || !rmw(io,Port::Gate,Port::GateBit,0))return rollback();
        return true;
    }
};
}
#endif
