// Run a single loaded user address space until its next INT 80h or time slice.
#include <unicorn/unicorn.h>
#include <unicorn/x86.h>
static void cpu_trap(uc_engine *uc, uint32_t interrupt, void *context) {
    ((UserFrame *)context)->vector = interrupt;
    uc_emu_stop(uc);
}
static void execute_hpx(Task *task) {
    static struct {
        uc_engine *cpu;
        u32 pid;
    } engines[TASKS];
    unsigned slot = (unsigned)(task - tasks);
    UserFrame *f = &task->frame;
    if (engines[slot].pid != task->pid) {
        if (engines[slot].cpu)
            uc_close(engines[slot].cpu);
        uc_engine *uc;
        CHECK(uc_open(UC_ARCH_X86, UC_MODE_64, &uc) == UC_ERR_OK);
        engines[slot].cpu = uc;
        engines[slot].pid = task->pid;
        for (unsigned page = 0; page < USER_PAGES; page++) {
            u64 pte = task->space.pt[page];
            if (!(pte & 1))
                continue;
            unsigned perms =
                UC_PROT_READ | ((pte & 2) ? UC_PROT_WRITE : 0) | ((pte >> 63) ? 0 : UC_PROT_EXEC);
            CHECK(uc_mem_map_ptr(uc, HPX_BASE + (u64)page * PAGE, PAGE, perms,
                                 (void *)(pte & 0x000ffffffffff000ull)) == UC_ERR_OK);
        }
        uc_hook hook;
        CHECK(uc_hook_add(uc, &hook, UC_HOOK_INTR, cpu_trap, f, 1, 0) == UC_ERR_OK);
    }
    uc_engine *uc = engines[slot].cpu;
    int regs[] = {UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX,   UC_X86_REG_RDX, UC_X86_REG_RSI,
                  UC_X86_REG_RDI, UC_X86_REG_RBP, UC_X86_REG_RSP,   UC_X86_REG_R8,  UC_X86_REG_R9,
                  UC_X86_REG_R10, UC_X86_REG_R11, UC_X86_REG_R12,   UC_X86_REG_R13, UC_X86_REG_R14,
                  UC_X86_REG_R15, UC_X86_REG_RIP, UC_X86_REG_EFLAGS};
    void *v[] = {&f->rax, &f->rbx, &f->rcx, &f->rdx, &f->rsi, &f->rdi, &f->rbp, &f->rsp, &f->r8,
                 &f->r9,  &f->r10, &f->r11, &f->r12, &f->r13, &f->r14, &f->r15, &f->rip, &f->flags};
    CHECK(uc_reg_write_batch(uc, regs, v, sizeof regs / sizeof *regs) == UC_ERR_OK);
    f->vector = 32;
    uc_err e = uc_emu_start(uc, f->rip, 0, 0, 100000);
    if (e != UC_ERR_OK)
        f->vector = 6;
    CHECK(uc_reg_read_batch(uc, regs, v, sizeof regs / sizeof *regs) == UC_ERR_OK);
}
