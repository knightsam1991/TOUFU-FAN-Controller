// SPDX-License-Identifier: MIT
using System;
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class TouFuFanDevice
    {
        public string SerialNumber { get; private set; }
        public bool IsPlaceholder { get { return _isDummy; } }

        private TouFuFanSerial _serial;
        private readonly IPluginLogger _logger;
        private readonly object _lock = new object();
        private bool _verified = false;
        private bool _present = true;
        private readonly bool _isDummy;
        private DateTime _lastDiagUtc = DateTime.MinValue;
        private string _lastDiagLogged = "";
        private int _lastClaimMask = -1;    /* -1 = 尚未下发；重连后重置，确保重新同步一次 */

        /* 通道数全部来自固件 HW_INFO，不写死 */
        private int _fanCount;
        private int _ctrlCount;
        private int _tempCount;

        public FanSensor[] FanSensors { get; private set; }
        public ControlSensor[] ControlSensors { get; private set; }
        public TempSensor[] TempSensors { get; private set; }

        public TouFuFanDevice(TouFuFanSerial serial, IPluginLogger logger)
        {
            _serial = serial;
            _logger = logger;
            SerialNumber = serial.SerialNumber;
            _present = true;
            _isDummy = false;
            AllocSensors(serial.FanChannelCount, serial.ControlChannelCount, serial.TempChannelCount);
        }

        public TouFuFanDevice()
        {
            SerialNumber = "DUMMY";
            _present = false;
            _isDummy = true;
            AllocSensors(1, 0, 0);
            MarkOffline();
        }

        private void AllocSensors(int fanCount, int controlCount, int tempCount)
        {
            _fanCount  = Clamp(fanCount, 0, 16);
            _ctrlCount = Clamp(controlCount, 0, _fanCount);
            _tempCount = Clamp(tempCount, 0, 16);

            FanSensors = new FanSensor[_fanCount];
            ControlSensors = new ControlSensor[_ctrlCount];
            TempSensors = new TempSensor[_tempCount];

            for (int i = 0; i < _fanCount; i++)
                FanSensors[i] = new FanSensor(SerialNumber, i);
            for (int i = 0; i < _ctrlCount; i++)
                ControlSensors[i] = new ControlSensor(SerialNumber, i);
            for (int i = 0; i < _tempCount; i++)
                TempSensors[i] = new TempSensor(SerialNumber, i);
        }

        private static int Clamp(int v, int lo, int hi)
        {
            if (v < lo) return lo;
            if (v > hi) return hi;
            return v;
        }

        public bool AttachSerial(TouFuFanSerial serial)
        {
            if (_isDummy) return false;

            /* 热插拔轮询每帧都会走到这里：同一串口、同一通道布局且仍在线时，
             * 保留原串口对象与已校验状态，不重置 _verified（刚扫描时已按 SN 匹配），
             * 也避免下一帧 Update 再发一条 >08 重复查 SN。 */
            if (_serial != null && _present &&
                _serial.PortName == serial.PortName &&
                serial.FanChannelCount == _fanCount &&
                serial.ControlChannelCount == _ctrlCount &&
                serial.TempChannelCount == _tempCount)
            {
                return false;
            }

            _serial = serial;
            _verified = false;
            _present = true;
            _lastClaimMask = -1;            /* 新对象/重启后固件 Claimed 归零，重新下发一次 */

            if (serial.FanChannelCount != _fanCount ||
                serial.ControlChannelCount != _ctrlCount ||
                serial.TempChannelCount != _tempCount)
            {
                AllocSensors(serial.FanChannelCount, serial.ControlChannelCount, serial.TempChannelCount);
                if (_logger != null)
                    _logger.Log(string.Format(
                        "[{0}] channel layout changed: fans={1} controls={2} temps={3}",
                        ShortSn(), _fanCount, _ctrlCount, _tempCount));
                return true;   /* 传感器集合变化，需上层重新同步 */
            }

            /* 同布局重连 / 换口：固件可能已重启或保活超时退回本地曲线，
             * 把已接管通道的占空比标为待重发，下一帧与接管掩码一起恢复 */
            MarkClaimedPending();
            return false;
        }

        private void MarkClaimedPending()
        {
            for (int i = 0; i < ControlSensors.Length; i++)
                ControlSensors[i].MarkPending();
        }

        public void SetPresent(bool present)
        {
            if (_isDummy) { MarkOffline(); return; }
            _present = present;
            if (!present) MarkOffline();
        }

        private void MarkOffline()
        {
            for (int i = 0; i < FanSensors.Length; i++) FanSensors[i].Value = null;
            for (int i = 0; i < TempSensors.Length; i++) TempSensors[i].SetReading(false, null);
        }

        public void Update()
        {
            lock (_lock)
            {
                if (_isDummy) { MarkOffline(); return; }
                if (!_present) { MarkOffline(); return; }
                try
                {
                    if (!_serial.IsOpen) _serial.Open();

                    if (!_verified)
                    {
                        string sn = _serial.QuerySerialNumber();
                        _verified = (sn != null && sn.Equals(SerialNumber, StringComparison.OrdinalIgnoreCase));
                        if (!_verified)
                        {
                            /* 校验不过说明这个 COM 口可能已经换成别的设备：只判离线，
                             * 本帧不读也不下发任何命令。设备条目与传感器保留（热插拔取舍），
                             * 下一帧会重试校验。 */
                            MarkOffline();
                            return;
                        }
                    }

                    if (_fanCount > 0)
                    {
                        int[] rpms = _serial.ReadAllRpm();
                        for (int i = 0; i < FanSensors.Length && i < rpms.Length; i++)
                            FanSensors[i].Value = rpms[i];
                    }

                    if (_tempCount > 0)
                    {
                        bool[] online;
                        int[] raw;
                        _serial.ReadAllTemp(_tempCount, out online, out raw);

                        bool anyOffline = false;
                        for (int i = 0; i < TempSensors.Length; i++)
                        {
                            bool ok = online[i] && raw[i] != 0x8000 && raw[i] != -32768;
                            if (!ok) anyOffline = true;
                            TempSensors[i].SetReading(ok, ok ? (float?)(raw[i] / 16.0f) : null);
                        }

                        if (anyOffline) LogDiag(online);
                    }

                    for (int i = 0; i < ControlSensors.Length; i++)
                    {
                        float pending;
                        if (!ControlSensors[i].TryGetPending(out pending)) continue;
                        /* 只有收到固件确认才清待发值；超时则保留到下一帧重试。
                         * 连续失败时不再逐路等超时，避免拖住本帧更新。 */
                        if (!_serial.SetPercent(i, (int)pending)) break;
                        ControlSensors[i].ClearPending(pending);
                    }

                    if (ControlSensors.Length > 0)
                    {
                        int mask = 0;
                        for (int i = 0; i < ControlSensors.Length && i < 16; i++)
                            if (ControlSensors[i].Claimed) mask |= 1 << i;
                        /* 掩码只在变化时发；首次（-1）必发 */
                        if (mask != _lastClaimMask)
                        {
                            int effective = _serial.SetClaimMask(mask);
                            if (effective == mask)
                            {
                                _lastClaimMask = mask;
                            }
                            else
                            {
                                /* 回显不符（超时或固件复位清过接管）：下一帧重发掩码，
                                 * 并把已接管通道的占空比补发一遍 */
                                _lastClaimMask = -1;
                                MarkClaimedPending();
                            }
                        }
                    }
                }
                catch
                {
                    MarkOffline();
                }
                finally
                {
                    if (_serial != null) _serial.Close();
                }
            }
        }

        private void LogDiag(bool[] online)
        {
            if (_logger == null) return;
            if ((DateTime.UtcNow - _lastDiagUtc).TotalMilliseconds < 2000) return;
            _lastDiagUtc = DateTime.UtcNow;

            string[] diag;
            try { diag = _serial.ReadTempDiag(_tempCount); }
            catch { return; }

            string msg = "";
            for (int i = 0; i < diag.Length && i < online.Length; i++)
            {
                if (online[i]) continue;
                msg += string.Format(" temp{0}: {1};", i, diag[i]);
            }
            if (msg.Length == 0 || msg == _lastDiagLogged) return;

            _lastDiagLogged = msg;
            _logger.Log("[" + ShortSn() + "]" + msg);
        }

        private string ShortSn()
        {
            if (string.IsNullOrEmpty(SerialNumber)) return "TFC-????";
            string s = SerialNumber;
            if (s.Length > 4) s = s.Substring(s.Length - 4);
            return "TFC-" + s.ToUpperInvariant();
        }

        public void Close()
        {
            /* 与可能正在进行的 Update() 互斥，避免 Close 把 _serial 关掉后 Update 继续读 */
            lock (_lock)
            {
                if (_serial != null) _serial.Close();
            }
        }
    }
}
