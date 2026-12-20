# T113-S3 板级移植

## 1. 接口和内核

T113-S3 的 Linux SoC 描述可参考 [主线 Linux DTS](https://github.com/torvalds/linux/blob/master/arch/arm/boot/dts/allwinner/sun8i-t113s.dtsi)。具体 UART 位置、复用引脚和收发器 DE/RE 连接由开发板原理图决定。

确认目标 Linux 已启用 TTY、8250 串口和对应的 DesignWare UART 驱动（主线内核通常涉及 `CONFIG_TTY`、`CONFIG_SERIAL_8250`、`CONFIG_SERIAL_8250_DW`）。厂商 SDK 的模块和命名可能不同。

板级设备树示意（仅当目标板的 UART1 和对应 pinctrl 节点已存在时适用）

```dts
&uart1 {
    pinctrl-names = "default";
    pinctrl-0 = <&uart1_pins>;
    status = "okay";
};
```

根据板级 DTS 核对实际 pinctrl 标签、引脚占用和串口别名后再编译设备树。请避开系统 console 正在使用的 UART。

## 2. 串口和 RS-485

UART 的逻辑电平经 RS-485 收发器接入总线，按收发器及从站手册连接差分线和参考地。优先采用带自动方向的收发器。如果硬件使用 RTS 控制半双工方向，需核对有效电平和内核驱动支持情况。详见 [Linux RS485 Serial Communications](https://www.kernel.org/doc/html/latest/driver-api/serial/serial-rs485.html)。本程序 `--rs485` 配置发送期间 RTS 有效，收到 `ioctl` 错误时，可通过日志排查驱动能力。

在开发板上检查设备节点和内核日志。

```sh
ls -l /dev/ttyS* /dev/ttyUSB* 2>/dev/null
dmesg | grep -iE 'tty|serial'
cat /proc/cmdline
```

## 3. 安装与启动

使用目标 SDK 交叉编译，复制可执行文件到板端。以下命令在 Linux 板端执行。

```sh
sudo install -m 755 t113-gateway /usr/local/bin/t113-gateway
sudo useradd --system --no-create-home t113-gateway
```

若采用 systemd，将 `deploy/t113-gateway.service` 复制至 `/etc/systemd/system/`，修改 `ExecStart` 里的串口及采集参数。若从站工作在 19200 baud，可追加 `--baud=19200`，并根据设备响应时间设置 `--timeout-ms=1500`。按实际串口设备所属组修改 `SupplementaryGroups`。

```sh
sudo systemctl daemon-reload
sudo systemctl enable --now t113-gateway
journalctl -u t113-gateway -f
```

快照位于 `/run/t113-gateway/snapshot.json`，默认仅采集服务用户可读写。BusyBox/Buildroot 的非 systemd 系统可由 init 脚本启动可执行程序并创建运行目录。

## 4. 测试与验收

| 测试 | 预期结果 |
| --- | --- |
| `make test` | 单元测试和 Linux PTY 模拟从站测试通过 |
| 正常传感器采集 | `online=true`，寄存器与设备手册一致 |
| 断开总线 | 超时后 `online=false`，逐步退避 |
| 恢复总线 | 成功采集后恢复一秒轮询 |
| 异常功能码 0x83 | 输出对应异常码，服务继续运行 |
| SIGTERM | 程序关闭串口并退出 |
| 系统重启 | systemd 部署情况下服务自动启动 |

建议在实际板端记录内核版本、工具链版本、串口节点、传感器型号、逻辑分析仪波形，并通过 `top` 和 `ps` 观察资源使用。以上实物测试需要真实开发板和从站。
