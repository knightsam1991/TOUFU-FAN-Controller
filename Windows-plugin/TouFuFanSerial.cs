// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO.Ports;
using System.Management;
using System.Text;

namespace FanControl.TouFuFanPlugin
{
    public class TouFuFanSerial : IDisposable
    {
        public const string VID = "1209";
        public const string Pid = "7E57";

        public string SerialNumber { get; private set; }
        public string PortName { get; private set; }

        /* 通道数由固件 HW_INFO (0x05) 上报，插件不写死。 */
        public int FanChannelCount { get; set; }
        public int ControlChannelCount { get; set; }
        public int TempChannelCount { get; set; }

        public bool IsOpen { get { return _port != null && _port.IsOpen; } }

        private SerialPort _port;

        public TouFuFanSerial(string portName, string serialNumber)
        {
            PortName = portName;
            SerialNumber = serialNumber;
        }

        public void Open()
        {
            if (IsOpen) return;

            /* 旧对象先释放，避免每帧重建时把上一个 SerialPort 的流/句柄漏给 GC */
            if (_port != null)
            {
                try { _port.Dispose(); } catch { }
                _port = null;
            }

            SerialPort p = new SerialPort(PortName, 115200, Parity.None, 8, StopBits.One);
            p.DtrEnable = true;
            p.RtsEnable = true;
            p.ReadTimeout = 500;
            p.WriteTimeout = 500;
            try
            {
                p.Open();
            }
            catch
            {
                try { p.Dispose(); } catch { }
                throw;
            }
            _port = p;
        }

        public void Close()
        {
            /* 每帧都会调用：关闭后必须 Dispose 并置 null，否则句柄会累积到 GC 终结 */
            SerialPort p = _port;
            _port = null;
            if (p == null) return;
            try { if (p.IsOpen) p.Close(); } catch { }
            try { p.Dispose(); } catch { }
        }

        // 0x00 read-all-rpm
        public int[] ReadAllRpm()
        {
            return SendRequest(">00\r\n", FanChannelCount);
        }

        /* 返回 true 表示收到固件确认；超时/应答不符返回 false，调用方保留待发值下帧重试 */
        public bool SetPercent(int index, int percent)
        {
            if (percent < 0) percent = 0;
            if (percent > 100) percent = 100;
            string res = SendRequestRaw(string.Format(">02{0:X2}{1:X2}\r\n", index, percent));
            if (string.IsNullOrEmpty(res) || !res.StartsWith("<")) return false;
            string expected = string.Format("<02|{0:X2}:{1:X2}", index, percent);
            return res.StartsWith(expected, StringComparison.OrdinalIgnoreCase);
        }

        /* 返回固件回显的生效位图；超时或应答非法返回 -1 */
        public int SetClaimMask(int mask)
        {
            if (!IsOpen) throw new InvalidOperationException("Serial not open");
            int lo = mask & 0xFF;
            int hi = (mask >> 8) & 0xFF;
            string res = SendRequestRaw(string.Format(">0B{0:X2}{1:X2}\r\n", lo, hi));
            if (string.IsNullOrEmpty(res) || !res.StartsWith("<")) return -1;
            string[] parts = res.TrimStart('<').TrimEnd('\r', '\n').Split('|');
            if (parts.Length < 2) return -1;
            string hex = parts[1].Trim();
            if (hex.Length < 4) return -1;
            int eff;
            if (!int.TryParse(hex.Substring(0, 4), System.Globalization.NumberStyles.HexNumber,
                              System.Globalization.CultureInfo.InvariantCulture, out eff))
                return -1;
            return eff;
        }

        /* count = 期望的通道数；0 表示调用方不关心应答内容（只发命令）。 */
        private int[] SendRequest(string cmd, int count)
        {
            if (!IsOpen) throw new InvalidOperationException("Serial not open");
            _port.DiscardInBuffer();
            _port.DiscardOutBuffer();
            _port.Write(cmd);

            string res = "";
            Stopwatch sw = Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < 500)
            {
                if (_port.BytesToRead == 0) { System.Threading.Thread.Sleep(2); continue; }
                res = _port.ReadLine();
                if (res.StartsWith("<")) break;
            }
            return ParseResponse(res, count);
        }

        private int[] ParseResponse(string res, int count)
        {
            int[] values = new int[count];
            if (count == 0 || string.IsNullOrEmpty(res) || !res.StartsWith("<")) return values;

            string[] parts = res.TrimStart('<').TrimEnd('\r', '\n').Split('|');
            if (parts.Length < 2) return values;

            string[] items = parts[1].TrimEnd(';').Split(';');
            foreach (string item in items)
            {
                if (!item.Contains(":")) continue;
                string[] kv = item.Split(':');
                if (kv.Length < 2) continue;
                int idx, val;
                if (!int.TryParse(kv[0], out idx)) continue;
                if (idx < 0 || idx >= count) continue;
                if (int.TryParse(kv[1], System.Globalization.NumberStyles.HexNumber,
                                 System.Globalization.CultureInfo.InvariantCulture, out val))
                    values[idx] = val;
            }
            return values;
        }

        // 0x09 read-all-temperature.
        // Response: <09|idx:online:temphex;...   (idx=00/01, online=0/1, temphex signed x16)
        public void ReadAllTemp(int count, out bool[] online, out int[] raw)
        {
            online = new bool[count];
            raw = new int[count];
            for (int i = 0; i < count; i++) { online[i] = false; raw[i] = 0x8000; }

            string res = SendRequestRaw(">09\r\n");
            if (string.IsNullOrEmpty(res) || res.Length < 2) return;

            string s = res.TrimStart('<').TrimEnd('\r', '\n');
            string[] parts = s.Split('|');
            if (parts.Length < 2) return;

            foreach (string item in parts[1].TrimEnd(';').Split(';'))
            {
                if (!item.Contains(":")) continue;
                string[] kv = item.Split(':');
                if (kv.Length < 3) continue;
                int idx;
                if (!int.TryParse(kv[0], out idx)) continue;
                if (idx < 0 || idx >= count) continue;
                online[idx] = (kv[1] == "1");
                int r;
                if (!int.TryParse(kv[2], System.Globalization.NumberStyles.HexNumber,
                                  System.Globalization.CultureInfo.InvariantCulture, out r)) continue;
                if (r > 0x7FFF) r -= 0x10000;
                raw[idx] = r;
            }
        }

        // 0x0A temperature diagnostics (bring-up only; the plugin just shows the reason).
        // Response: <0A|idx:presence:rise:9bytes:crc:reason;...
        //   reason 0=OK 1=NO-DEVICE 2=BUS-LOW 3=CRC 4=RANGE 5=NO-DATA
        public string[] ReadTempDiag(int count)
        {
            string[] info = new string[count];
            for (int i = 0; i < count; i++) info[i] = "";

            string res = SendRequestRaw(">0A\r\n");
            if (string.IsNullOrEmpty(res) || res.Length < 2) return info;

            string[] parts = res.TrimStart('<').TrimEnd('\r', '\n').Split('|');
            if (parts.Length < 2) return info;

            foreach (string item in parts[1].TrimEnd(';').Split(';'))
            {
                if (!item.Contains(":")) continue;
                string[] kv = item.Split(':');
                if (kv.Length < 6) continue;

                int idx;
                if (!int.TryParse(kv[0], out idx)) continue;
                if (idx < 0 || idx >= count) continue;

                int rise;
                if (!int.TryParse(kv[2], System.Globalization.NumberStyles.HexNumber,
                                  System.Globalization.CultureInfo.InvariantCulture, out rise))
                    rise = -1;

                string reason;
                switch (kv[5])
                {
                    case "0": reason = "OK"; break;
                    case "1": reason = "NO DEVICE"; break;
                    case "2": reason = "BUS LOW"; break;
                    case "3": reason = "CRC ERR"; break;
                    case "4": reason = "OUT OF RANGE"; break;
                    case "5": reason = "NO DATA"; break;
                    default:  reason = "?"; break;
                }

                info[idx] = rise == 0xFFFF
                    ? reason + " (no pull-up)"
                    : reason + " (rise " + rise + "us)";
            }
            return info;
        }

        public string QuerySerialNumber()
        {
            string res = SendRequestRaw(">08\r\n");
            if (string.IsNullOrEmpty(res) || !res.StartsWith("<")) return null;
            string[] parts = res.TrimStart('<').TrimEnd('\r', '\n').Split('|');
            if (parts.Length < 2) return null;
            return parts[1].Trim();
        }

        private string SendRequestRaw(string cmd)
        {
            if (!IsOpen) throw new InvalidOperationException("Serial not open");
            _port.DiscardInBuffer();
            _port.DiscardOutBuffer();
            _port.Write(cmd);
            string res = "";
            Stopwatch sw = Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < 500)
            {
                if (_port.BytesToRead == 0) { System.Threading.Thread.Sleep(2); continue; }
                res = _port.ReadLine();
                if (res.StartsWith("<")) break;
            }
            return res;
        }

        // Enumerate our USB CDC ports. The real serial number comes from the
        // firmware (flash UID, via cmd 0x08) because Windows does NOT use the
        // Pico USB serial as the device instance id -> PNPDeviceID tail is an
        // unstable USB instance path (e.g. 7&21AB3AAC&0&0000).
        /* 扫描缓存：PNP 条目（PNPDeviceID）和 COM 口都没变时，设备一直是同一台，
         * 复用上次探测到的 SN / HW_INFO，不必每轮对每个已在线端口重新开口发 >08/>05
         * （设备忙或休眠时每口最坏要等 1 s 以上，会把插件线程拖住）。
         * PNP 条目消失、COM 号变化或探测失败时清除缓存，下次重新探测。 */
        private sealed class ProbeEntry
        {
            public string Port;
            public string Sn;
            public HwInfo Hw;
        }

        private static readonly object s_cacheLock = new object();
        private static readonly Dictionary<string, ProbeEntry> s_probeCache = new Dictionary<string, ProbeEntry>();

        public static bool EnumerateDevices(out List<TouFuFanSerial> list)
        {
            list = new List<TouFuFanSerial>();
            HashSet<string> seen = new HashSet<string>();
            bool ok = false;
            try
            {
                using (ManagementObjectSearcher searcher = new ManagementObjectSearcher(
                    "SELECT * FROM Win32_PnPEntity WHERE PNPClass='Ports'"))
                using (ManagementObjectCollection results = searcher.Get())
                {
                    ok = true;
                    foreach (ManagementObject obj in results)
                    {
                        using (obj)
                        {
                            try
                            {
                                string pnpId = obj["PNPDeviceID"] as string;
                                string name = obj["Name"] as string;
                                if (pnpId == null || name == null) continue;
                                if (!pnpId.Contains("VID_" + VID + "&PID_" + Pid)) continue;

                                string port = ExtractComPort(name);
                                if (port == null) continue;
                                seen.Add(pnpId);

                                string sn;
                                HwInfo hw;
                                if (!ResolvePort(pnpId, port, out sn, out hw)) continue;

                                TouFuFanSerial dev = new TouFuFanSerial(port, sn);
                                dev.FanChannelCount     = hw.Fan;
                                dev.ControlChannelCount = hw.Control;
                                dev.TempChannelCount    = hw.Temp;
                                list.Add(dev);
                            }
                            catch
                            {
                                /* 单个 PNP 对象读属性失败（设备刚拔出等）：跳过该项，不影响其余端口 */
                            }
                        }
                    }
                }
            }
            catch
            {
                /* WMI 查询本身失败：整次枚举作废，调用方不能拿空列表判所有设备离线 */
                ok = false;
                list.Clear();
                return false;
            }

            lock (s_cacheLock)
            {
                List<string> stale = null;
                foreach (string k in s_probeCache.Keys)
                {
                    if (seen.Contains(k)) continue;
                    (stale ?? (stale = new List<string>())).Add(k);
                }
                if (stale != null) foreach (string k in stale) s_probeCache.Remove(k);
            }
            return ok;
        }

        private static bool ResolvePort(string pnpId, string port, out string sn, out HwInfo hw)
        {
            lock (s_cacheLock)
            {
                ProbeEntry e;
                if (s_probeCache.TryGetValue(pnpId, out e) && e.Port == port)
                {
                    sn = e.Sn;
                    hw = e.Hw;
                    return true;
                }
            }

            string freshSn;
            HwInfo freshHw;
            if (!ProbePort(port, out freshSn, out freshHw))
            {
                lock (s_cacheLock) s_probeCache.Remove(pnpId);
                sn = null;
                hw = new HwInfo();
                return false;
            }
            lock (s_cacheLock)
            {
                ProbeEntry e = new ProbeEntry();
                e.Port = port;
                e.Sn = freshSn;
                e.Hw = freshHw;
                s_probeCache[pnpId] = e;
            }
            sn = freshSn;
            hw = freshHw;
            return true;
        }

        // 开一次口，同时问 SN (0x08) 和硬件信息 (0x05)。扫描频率高，少开一次口就少一次撞端口的机会。
        private static bool ProbePort(string portName, out string sn, out HwInfo hw)
        {
            sn = null;
            hw = new HwInfo();
            SerialPort p = null;
            try
            {
                p = new SerialPort(portName, 115200, Parity.None, 8, StopBits.One);
                p.ReadTimeout = 500;
                p.WriteTimeout = 500;
                p.DtrEnable = true;
                p.RtsEnable = true;
                p.Open();

                string r1 = SendOnPort(p, ">08\r\n", 600);
                if (string.IsNullOrEmpty(r1) || !r1.StartsWith("<")) return false;
                string[] parts = r1.TrimStart('<').TrimEnd('\r', '\n').Split('|');
                if (parts.Length < 2) return false;
                sn = parts[1].Trim();
                if (string.IsNullOrEmpty(sn)) return false;

                string r2 = SendOnPort(p, ">05\r\n", 500);
                if (!string.IsNullOrEmpty(r2) && r2.StartsWith("<")) ParseHwInfo(r2, hw);
                return true;
            }
            catch { return false; }
            finally
            {
                /* 每轮扫描都会为候选口建 SerialPort：Close 不会释放句柄/流，必须 Dispose */
                if (p != null)
                {
                    try { if (p.IsOpen) p.Close(); } catch { }
                    try { p.Dispose(); } catch { }
                }
            }
        }

        private static string SendOnPort(SerialPort p, string cmd, int timeoutMs)
        {
            p.DiscardInBuffer();
            p.DiscardOutBuffer();
            p.Write(cmd);
            string res = "";
            Stopwatch sw = Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < timeoutMs)
            {
                if (p.BytesToRead == 0) { System.Threading.Thread.Sleep(2); continue; }
                res = p.ReadLine();
                if (res.StartsWith("<")) break;
            }
            return res;
        }

        private static string ExtractComPort(string name)
        {
            int idx = name.IndexOf("COM", StringComparison.OrdinalIgnoreCase);
            if (idx < 0) return null;
            StringBuilder sb = new StringBuilder();
            for (int i = idx + 3; i < name.Length && char.IsDigit(name[i]); i++)
                sb.Append(name[i]);
            return sb.Length > 0 ? "COM" + sb.ToString() : null;
        }

        public class HwInfo
        {
            public int Fan = 10;
            public int Control = 10;
            public int Temp = 2;
        }

        private static void ParseHwInfo(string res, HwInfo hw)
        {
            int v;

            v = ParseHexField(res, "FAN_CHANNELS_TOTAL:");
            if (v >= 0) hw.Fan = v;

            v = ParseHexField(res, "CONTROL_CHANNELS:");
            hw.Control = (v >= 0) ? v : hw.Fan;   /* 老固件没有这个键：一路风扇配一路控制 */

            v = ParseHexField(res, "TEMP_CHANNELS:");
            if (v >= 0) hw.Temp = v;

            if (hw.Fan < 0) hw.Fan = 0;
            if (hw.Fan > 16) hw.Fan = 16;
            if (hw.Control < 0) hw.Control = 0;
            if (hw.Control > hw.Fan) hw.Control = hw.Fan;
            if (hw.Temp < 0) hw.Temp = 0;
            if (hw.Temp > 16) hw.Temp = 16;
        }

        /* 取 "KEY:xx" 里的十六进制数（1~2 位），找不到返回 -1 */
        private static int ParseHexField(string res, string key)
        {
            if (string.IsNullOrEmpty(res)) return -1;
            int i = res.IndexOf(key, StringComparison.Ordinal);
            if (i < 0) return -1;
            i += key.Length;

            int start = i;
            while (i < res.Length && (i - start) < 2 && IsHexDigit(res[i])) i++;
            if (i == start) return -1;

            try { return Convert.ToInt32(res.Substring(start, i - start), 16); }
            catch { return -1; }
        }

        private static bool IsHexDigit(char c)
        {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
        }

        public void Dispose() { Close(); }
    }
}
