#include "cpu_common.h"

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */
void fetch(CPU *cpu) // 本轮的作用是把所有操作通过更改 cpu 结构体中的参数来记住
{
    // 1. 读取指令首字节，提取 icode 和 ifun
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);// 在这之前，指令已经被写入 cpu->memory，且 pc 已经指向首地址
    if (cpu->stat != AOK) return; // read_mem 会判断 pc 是否越界读取

    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 0xF); // 提取操作数

    // 2. 根据指令类型生成控制信号
    int need_regids = 0;
    int need_valC = 0;
    int max_ifun = 0; // 统一处理所有操作，初始化局部变量

    switch (cpu->icode) { // 根据头文件中定义的枚举常量进行指令分类
        case I_HALT:
        case I_NOP:
        case I_RET:
            break;

        case I_RRMOVQ:
            need_regids = 1;
            max_ifun = 6;
            break;

        case I_IRMOVQ:
        case I_RMMOVQ:
        case I_MRMOVQ:
            need_regids = 1;
            need_valC = 1;
            break;

        case I_ALU:
            need_regids = 1;
            max_ifun = 3;
            break;

        case I_JMP:
            need_valC = 1;
            max_ifun = 6;
            break;

        case I_CALL:
            need_valC = 1;
            break;

        case I_PUSHQ:
        case I_POPQ:
            need_regids = 1;
            break;

        default: // 处理未定义的 icode（0xC~0xF）
            cpu->stat = INS;
            return;
    }

    // 3. 校验功能编码 ifun
    if (cpu->ifun > max_ifun) { // 防止 fun 超过阈值
        cpu->stat = INS;
        return;
    }

    // 4. 处理合法的 halt 指令
    if (cpu->icode == I_HALT) { // 刚才的 break 只跳出 switch，这里正式覆盖状态；nop 和 ret 要继续往下走
        cpu->stat = HLT;
        return;
    }

    // 5. 初始化取指阶段的中间信号和读取游标
    cpu->rA = RNONE; // 枚举定义中，RNONE 代表 0xF
    cpu->rB = RNONE;
    cpu->valC = 0; // 清除上轮残留

    uint64_t pos = cpu->pc + 1; // 这里定义 pos 而不是直接移动 pc 是为了统一处理

    // 6. 按需读取并校验寄存器字节
    if (need_regids) {
        uint64_t regbyte = read_mem(cpu, pos, 1); // 读取寄存器位
        if (cpu->stat != AOK) return;

        cpu->rA = (int)(regbyte >> 4);
        cpu->rB = (int)(regbyte & 0xF); // 分离两个寄存器

        int expect_rA_none = (cpu->icode == I_IRMOVQ);
        int expect_rB_none = (cpu->icode == I_PUSHQ ||
                             cpu->icode == I_POPQ);

        if ((cpu->rA == RNONE) != expect_rA_none ||
            (cpu->rB == RNONE) != expect_rB_none) {
            cpu->stat = INS;
            return; // 防止 F 出现在不应该出现的位置，以及应该出现 F 的位置有正常寄存器
        }

        pos += 1;
    }

    // 7. 按需读取八字节常数
    if (need_valC) {
        cpu->valC = read_mem(cpu, pos, 8);
        if (cpu->stat != AOK) return;

        pos += 8; // 这样统一处理了 9、10 bytes 的情况
    }

    // 8. 计算顺序执行时的下一条指令地址
    cpu->valP = pos; // 这只是一个可能的地址，因为可能出现 call、jump 这种
}

void decode(CPU *cpu) 
// 核心任务是给 valA 和 valB 赋值。rA、rB 并不一定是真的要读取的东西。如果是就直接赋值；不是，一般就考虑 rsp
{
    // 1. 默认不读取任何寄存器
    int srcA = RNONE; // src 是真的选择出来的序号
    int srcB = RNONE; // 指令中写明的寄存器，不一定是执行时需要读取的寄存器。尤其是涉及到栈的情况

    // 2. 选择源寄存器 A
    switch (cpu->icode) {
        case I_RRMOVQ:
        case I_RMMOVQ:
        case I_ALU:
        case I_PUSHQ:
            srcA = cpu->rA; // 以上情况都要读取 rA
            break;

        case I_POPQ:
        case I_RET:
            srcA = RSP; // 以上情况都去读取 rsp
            break; // 这里不用退一步 rsp，这个过程在后面统一处理

        default: // 不需要设置 INS，这在 fetch 中已经处理过了
            break;
    }

    // 3. 选择源寄存器 B
    switch (cpu->icode) {
        case I_ALU:
        case I_RMMOVQ: // RM 两个都要读，是因为其中一个寄存器存放地址
        case I_MRMOVQ:
            srcB = cpu->rB; // 以上情况读取 rB
            break;

        case I_PUSHQ: // 读取 rsp 中的地址
        case I_POPQ: // pop 存在两条通路，valA 用于读取原栈顶内存，valB 用于计算新 RSP。可以考虑把这个设为思考点 
        case I_CALL: // 需要先压栈，所以要知道 rsp
        case I_RET: // 和 pop 一样，区别在于 ret 把弹出的值写入 PC
            srcB = RSP;
            break;

        default:
            break;
    }

    // 4. 统一读取寄存器，RNONE 对应的值为 0
    cpu->valA = (srcA == RNONE) ? 0 : cpu->reg[srcA]; // 不需要读取源寄存器，则对应的 val 置零
    cpu->valB = (srcB == RNONE) ? 0 : cpu->reg[srcB]; // 如果所有操作都利用 rA、rB，实际上可以直接写这两行
}

void execute(CPU *cpu) // decoder 和 fetcher 提供了 valA、B、C
// 与上阶段相同，真正执行计算的应该是 aluA、B，运算的方式用 alufun 来确定，结果放到 valE 中，同时更新条件数
// 可以被讨论的是，例如 irmovq 不涉及运算，但为了复用：aluA = cpu->valC;aluB = 0;cpu->valE = aluB + aluA;
{
    // 1. 初始化 ALU 输入和中间信号
    uint64_t aluA = 0;
    uint64_t aluB = 0;
    int alufun = 0;

    cpu->valE = 0;
    cpu->cnd = 0;

    // 2. 根据指令类型选择 ALU 操作数
    switch (cpu->icode) {
        case I_RRMOVQ:
            aluA = cpu->valA;
            break;

        case I_IRMOVQ:
            aluA = cpu->valC;
            break;

        case I_RMMOVQ:
        case I_MRMOVQ:
            aluA = cpu->valC;
            aluB = cpu->valB; // 到 memory 阶段才会同时使用 valE 和valA
            break;

        case I_ALU:
            aluA = cpu->valA;
            aluB = cpu->valB;
            alufun = cpu->ifun;
            break;

        case I_CALL:
        case I_PUSHQ: // 这俩要让栈指针减 8
            aluA = (uint64_t)-8; // 由于无符号，这里要先转换
            aluB = cpu->valB;
            break;

        case I_RET:
        case I_POPQ: // 这俩要让栈指针加 8
            aluA = 8;
            aluB = cpu->valB;
            break; // call & push 和 ret & pop 归于两类，可以作为感触
            // 要注意，这里还没有完成完整的压栈和弹栈。我们只读取了地址。具体步骤在 memory 和 write back 完成

        default: // halt、nop、jXX 这些指令无需计算
            break;
    }

    // 3. 统一执行 ALU 运算
    switch (alufun) { // 默认加法，只有在专门 Opq 的时候考虑其他运算
        case 0:
            cpu->valE = aluB + aluA;
            break;

        case 1:
            cpu->valE = aluB - aluA;
            break;

        case 2:
            cpu->valE = aluB & aluA;
            break;

        case 3:
            cpu->valE = aluB ^ aluA;
            break;
    }

    // 4. 仅 OPq 更新条件码
    if (cpu->icode == I_ALU) {
        cpu->zf = (cpu->valE == 0); // 是否为 0
        cpu->sf = (int)(cpu->valE >> 63); // 补码意义下是否为负数

        int signA = (int)(aluA >> 63);
        int signB = (int)(aluB >> 63);
        int signE = cpu->sf; // 提出它们的符号位

        cpu->of = 0; // 默认不溢出

        if (alufun == 0) {
            cpu->of = (signA == signB) &&
                      (signE != signB); // 同号相加变异号
        } else if (alufun == 1) {
            cpu->of = (signA != signB) &&
                      (signE != signB); // 异号相减与被减数异号
        }
    }

    // 5. 条件传送与条件跳转
    if (cpu->icode == I_RRMOVQ ||
        cpu->icode == I_JMP) { // 它们的 7 个 ifun 具有完全相同的含义
        cpu->cnd = check_cond(cpu, cpu->ifun); // 读取 ifun 和条件码，返回 1 就表示跳转和传送
    }
}

void memory_stage(CPU *cpu) //阶段的核心任务只有两个：
// 读内存： 将读取到的数据保存到 valM；写内存： 将指定的数据写入 memory[]
// 注意有些地址用 valE，有些用 valA // 可以考虑把局部控制变量当作感触
{
    // 1. 初始化访存控制信号
    int mem_read = 0;
    int mem_write = 0;

    uint64_t mem_addr = 0;
    uint64_t mem_data = 0;

    cpu->valM = 0;

    // 2. 根据指令类型选择访存方式、地址和数据
    switch (cpu->icode) { // 这里困难的问题是去追踪参数、寄存器，val 这些量的流动
        case I_RMMOVQ:
        case I_PUSHQ:
            mem_write = 1;
            mem_addr = cpu->valE;
            mem_data = cpu->valA; // 我们这里使用的是内存栈，所以会一起处理
            break;

        case I_CALL:
            mem_write = 1;
            mem_addr = cpu->valE;
            mem_data = cpu->valP;
            break;

        case I_MRMOVQ:
            mem_read = 1;
            mem_addr = cpu->valE;
            break;

        case I_POPQ:
        case I_RET:
            mem_read = 1;
            mem_addr = cpu->valA;
            break;

        default:
            break;
    }

    // 3. 统一执行内存读取
    if (mem_read) {
        cpu->valM = read_mem(cpu, mem_addr, 8);
    }

    // 4. 统一执行内存写入
    if (mem_write) {
        write_mem(cpu, mem_addr, 8, mem_data);
    }
}

void write_back(CPU *cpu) // 本阶段处理将结果写入哪个寄存器
// 为什么存在两条回路：分别覆盖 ALU 计算和内存读取。在所有可能中，只有 pop 会存在两个 dst
{
    // 1. 默认不写入任何寄存器
    int dstE = RNONE;
    int dstM = RNONE;

    // 2. 选择 valE 的目的寄存器
    switch (cpu->icode) {
        case I_RRMOVQ:
            if (cpu->cnd) {
                dstE = cpu->rB;
            }
            break;

        case I_IRMOVQ:
        case I_ALU:
            dstE = cpu->rB;
            break;

        case I_CALL:
        case I_RET:
        case I_PUSHQ:
        case I_POPQ:
            dstE = RSP;
            break;

        default:
            break;
    }

    // 3. 选择 valM 的目的寄存器
    switch (cpu->icode) {
        case I_MRMOVQ:
        case I_POPQ:
            dstM = cpu->rA;
            break;

        default:
            break;
    }

    // 4. 统一写回寄存器
    if (dstE != RNONE) {
        cpu->reg[dstE] = cpu->valE;
    }

    if (dstM != RNONE) {
        cpu->reg[dstM] = cpu->valM;
    }
} // 本部分几乎是 Decode 的镜像

void update_pc(CPU *cpu) // 下一条指令可能来源于三个地方：
// valP，顺序执行，来自于 Fetcher；valC 跳转地址，来自于 Fetcher；valM，从栈弹出，来自于 memory
{
    // 1. 默认顺序执行下一条指令
    uint64_t new_pc = cpu->valP;

    // 2. 根据指令类型选择下一条指令地址
    switch (cpu->icode) {
        case I_CALL:
            new_pc = cpu->valC;
            break;

        case I_JMP:
            if (cpu->cnd) {
                new_pc = cpu->valC;
            }
            break;

        case I_RET:
            new_pc = cpu->valM;
            break;

        default: // 对于 halt 和异常，在 main() 中只有 stat == AOK 才会调用 update，所以不用考虑
            break;
    }

    // 3. 统一更新 PC
    cpu->pc = new_pc;
}
