// SPDX-License-Identifier: MIT
using System.Collections.Generic;
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class DeviceManager
    {
        private const string DummyKey = "DUMMY";
        private readonly Dictionary<string, TouFuFanDevice> _devices = new Dictionary<string, TouFuFanDevice>();
        private readonly IPluginLogger _logger;

        public DeviceManager(IPluginLogger logger) { _logger = logger; }

        public IReadOnlyCollection<TouFuFanDevice> Devices { get { return _devices.Values; } }

        // DUMMY 永久常驻：FanControl 要求 Load() 后至少 1 个传感器，且注册过的不能消失。
        // 名字固定 "DUMMY"，不显示设备 IP / 域名。
        public void EnsurePlaceholder()
        {
            if (!_devices.ContainsKey(DummyKey))
                _devices[DummyKey] = new TouFuFanDevice();
        }

        public bool ScanAndSync()
        {
            bool changed = false;

            List<TouFuFanSerial> enumerated;
            if (!TouFuFanSerial.EnumerateDevices(out enumerated))
                return changed;   /* WMI 枚举失败：保持上一轮在线状态，不能把全部设备判离线 */

            var found = new Dictionary<string, TouFuFanSerial>();
            foreach (TouFuFanSerial s in enumerated)
                found[s.SerialNumber] = s;

            foreach (KeyValuePair<string, TouFuFanSerial> kv in found)
            {
                if (!_devices.ContainsKey(kv.Key))
                {
                    _devices[kv.Key] = new TouFuFanDevice(kv.Value, _logger);
                    changed = true;
                }
                else
                {
                    if (_devices[kv.Key].AttachSerial(kv.Value)) changed = true;
                }
            }

            foreach (KeyValuePair<string, TouFuFanDevice> kv in _devices)
                kv.Value.SetPresent(found.ContainsKey(kv.Key));

            return changed;
        }

        public void CloseAll()
        {
            foreach (TouFuFanDevice d in _devices.Values) d.Close();
            _devices.Clear();
        }
    }
}
