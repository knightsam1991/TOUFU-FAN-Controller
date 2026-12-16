// SPDX-License-Identifier: MIT
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class TempSensor : IPluginSensor
    {
        // 通道顺序与固件一致：ch0 板载 = BRT，ch1 外接 = RMT。
        // 再多的通道（固件以后扩）走 "Temp #n"。
        private static readonly string[] TEMP_LABEL = { "BRT", "RMT" };

        private readonly string _sn;
        private readonly int _index;

        public TempSensor(string sn, int index)
        {
            _sn = sn;
            _index = index;
        }

        public string Id { get { return _sn + "/Temp/" + _index; } }

        public string Name
        {
            get
            {
                string label = (_index >= 0 && _index < TEMP_LABEL.Length)
                    ? TEMP_LABEL[_index]
                    : "Temp #" + (_index + 1);
                return "[" + ShortSn() + "] " + label;
            }
        }

        public float? Value { get; private set; }

        public void Update() { }

        public void SetReading(bool online, float? celsius)
        {
            Value = online ? celsius : null;
        }

        private string ShortSn()
        {
            if (string.IsNullOrEmpty(_sn)) return "TFC-????";
            string s = _sn;
            if (s.Length > 4) s = s.Substring(s.Length - 4);
            return "TFC-" + s.ToUpperInvariant();
        }
    }
}
