// SPDX-License-Identifier: MIT
using System;
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class FanSensor : IPluginSensor
    {
        private readonly string _sn;
        private readonly int _index;

        public FanSensor(string sn, int index)
        {
            _sn = sn;
            _index = index;
        }

        public string Id { get { return _sn + "/Fan/" + _index; } }

        public string Name
        {
            get
            {
                if (_sn == "DUMMY") return "DUMMY";
                return "[" + ShortSn() + "] Fan #" + (_index + 1);
            }
        }

        public float? Value { get; set; }

        public void Update() { }

        private string ShortSn()
        {
            if (string.IsNullOrEmpty(_sn)) return "TFC-????";
            string s = _sn;
            if (s.Length > 4) s = s.Substring(s.Length - 4);
            return "TFC-" + s.ToUpperInvariant();
        }
    }
}
