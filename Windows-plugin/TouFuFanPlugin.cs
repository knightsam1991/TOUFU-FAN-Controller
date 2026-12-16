// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class TouFuFanPlugin : IPlugin2, IPlugin3
    {
        private readonly IPluginLogger _logger;
        private readonly DeviceManager _manager;
        private IPluginSensorsContainer _container;

        private int _scanCounter = 0;
        private const int SCAN_EVERY_N_FRAMES = 2;

        public event Action RefreshRequested;

        public TouFuFanPlugin(IPluginLogger logger)
        {
            _logger = logger;
            _manager = new DeviceManager(logger);
        }

        public string Name { get { return "TouFu Fan Controller"; } }

        public void Initialize() { if (_logger != null) _logger.Log("TouFu Fan Controller plugin loaded."); }

        public void Load(IPluginSensorsContainer container)
        {
            _container = container;
            _manager.ScanAndSync();
            _manager.EnsurePlaceholder();   // 无设备时加 DUMMY，避免 FanControl "has no sensors"
            SyncSensors();
            LogLayout();
        }

        private void LogLayout()
        {
            if (_logger == null) return;
            int fans = 0, ctrls = 0, temps = 0;
            foreach (TouFuFanDevice d in _manager.Devices)
            {
                if (d.IsPlaceholder) continue;   // DUMMY 的 1 路占位风扇不算进上报数
                fans += d.FanSensors.Length;
                ctrls += d.ControlSensors.Length;
                temps += d.TempSensors.Length;
            }
            _logger.Log(string.Format("TouFu Fan Controller: {0} fan(s), {1} control(s), {2} temp(s) reported by device.",
                                      fans, ctrls, temps));
        }

        public void Update()
        {
            _scanCounter++;
            if (_scanCounter >= SCAN_EVERY_N_FRAMES)
            {
                _scanCounter = 0;
                if (_manager.ScanAndSync())
                {
                    SyncSensors();
                    Action h = RefreshRequested;
                    if (h != null) h();
                }
            }

            IReadOnlyCollection<TouFuFanDevice> devices = _manager.Devices;
            if (devices.Count == 0) return;

            if (devices.Count == 1)
            {
                foreach (TouFuFanDevice d in devices) d.Update();
            }
            else
            {
                List<Task> tasks = new List<Task>();
                foreach (TouFuFanDevice dev in devices)
                {
                    TouFuFanDevice d = dev;
                    tasks.Add(Task.Run(new Action(d.Update)));
                }
                try { Task.WaitAll(tasks.ToArray()); } catch { }
            }
        }

        public void Close()
        {
            _manager.CloseAll();
            _container = null;
        }

        private void SyncSensors()
        {
            if (_container == null) return;
            List<IPluginSensor> wantFan = new List<IPluginSensor>();
            List<IPluginControlSensor> wantCtrl = new List<IPluginControlSensor>();
            List<IPluginSensor> wantTemp = new List<IPluginSensor>();
            foreach (TouFuFanDevice dev in _manager.Devices)
            {
                foreach (FanSensor f in dev.FanSensors) wantFan.Add(f);
                foreach (ControlSensor c in dev.ControlSensors) wantCtrl.Add(c);
                foreach (TempSensor t2 in dev.TempSensors) wantTemp.Add(t2);
            }
            Sync<IPluginSensor>(_container.FanSensors, wantFan);
            Sync<IPluginControlSensor>(_container.ControlSensors, wantCtrl);
            Sync<IPluginSensor>(_container.TempSensors, wantTemp);
        }

        private static void Sync<T>(List<T> target, List<T> want) where T : class
        {
            HashSet<T> wantSet = new HashSet<T>(want);
            target.RemoveAll(x => !wantSet.Contains(x));
            foreach (T w in want)
                if (!target.Contains(w)) target.Add(w);
        }
    }
}
