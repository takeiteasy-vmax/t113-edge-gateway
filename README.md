# T113 Edge Gateway

[![Linux and ARM build](https://github.com/takeiteasy-vmax/t113-edge-gateway/actions/workflows/ci.yml/badge.svg)](https://github.com/takeiteasy-vmax/t113-edge-gateway/actions/workflows/ci.yml)

面向全志 T113-S3（ARM Cortex-A7）的轻量级工业数据采集网关。使用 C 和 Linux 原生接口实现 Modbus RTU 主站，将 RS-485 传感器寄存器转换为本地 JSON 快照，可作为边缘数据采集和上位机通信的基础模块。

## 系统架构

```mermaid
flowchart LR
    S[Modbus RTU 从站] <-->|RS-485| U[UART + 收发器]
    U <-->|Linux TTY| G[t113-gateway]
    G --> P[协议校验与寄存器解析]
    P --> J[原子 JSON 快照]
    G --> R[超时与退避恢复]
    J --> A[本地上位机或业务进程]
```

## 主要实现

- C11 实现 Modbus 功能码 0x03（Read Holding Registers），支持 1–125 个寄存器、CRC-16、异常响应和帧长度校验。
- `termios` 配置 UART（默认 9600 baud、8N1，支持多档波特率），支持自动方向 RS-485 转接器以及可选内核 `TIOCSRS485` 模式。
- 非阻塞串口、`poll()` 和单调时钟绝对截止时间，处理短读、短写和信号中断。
- 断线重新打开设备，失败退避 1–8 秒，通信恢复后自动复位退避时间。
- 通过同目录临时文件和 `rename()` 原子发布 JSON，有通信异常时清空寄存器并报告状态。
- ARMv7 交叉编译、systemd 常驻服务、协议单元测试及 Linux PTY 故障注入测试。

## 快速开始

Linux 主机需要 GCC、Make 和 Python 3（仅用于测试）。

```sh
git clone https://github.com/takeiteasy-vmax/t113-edge-gateway.git
cd t113-edge-gateway
make
make test
```

ARM Linux 交叉编译（Debian/Ubuntu 为例）

```sh
sudo apt install gcc-arm-linux-gnueabihf
make CROSS_COMPILE=arm-linux-gnueabihf- BUILD=build-arm \
     CFLAGS='-O2 -Wall -Wextra -Werror -std=c11 -mcpu=cortex-a7'
file build-arm/t113-gateway
```

请使用与目标 rootfs ABI 及 libc 匹配的 SDK 工具链。运行示例以下假设串口与从站已经连接。

```sh
./t113-gateway /dev/ttyS1 1 0 2 /tmp/snapshot.json
cat /tmp/snapshot.json
```

参数依次为串口设备、从站地址、起始寄存器（协议零基地址）、寄存器数量及快照路径。如果 UART 驱动和板载电路支持 RTS 方向控制，可在末尾追加 `--rs485`。也可以使用 `--baud=19200` 和 `--timeout-ms=1000` 调整波特率与单次事务超时。支持 9600、19200、38400、57600、115200 baud，超时范围 100–60000 ms，默认 1500 ms。

示例快照（模拟数据）

```json
{"timestamp": 1760000000, "online": true, "successes": 12, "failures": 1, "exception": 0, "registers": [42, 256]}
```

寄存器为无符号 16 位原始值，传感器比例因子及单位由业务端根据设备手册解释。`online` 对应最近一次采集结果。读取方应结合时间戳判断数据是否陈旧。

## 项目结构

| 路径 | 作用 |
| --- | --- |
| `src/rtu.c` | 独立 Modbus RTU 编解码 |
| `src/main.c` | UART 传输、重试、采集服务、JSON 快照 |
| `tests/test_rtu.c` | CRC、响应边界、异常帧测试 |
| `tests/test_gateway.py` | 伪串口通信、故障注入与设备热插拔恢复 |
| `deploy/` | systemd 服务示例 |
| `docs/bringup.md` | T113-S3 板级移植及验收步骤 |

## 板级移植与项目状态

详见 [T113-S3 Bring-up](docs/bringup.md)。当前提供 Linux 用户态实现及主机验证流程，T113-S3 实物硬件联调、具体板卡引脚和长时间稳定性仍待确认。当前版本为单串口、单从站轮询，使用可配置波特率和固定 8N1 帧格式。

## License

MIT
