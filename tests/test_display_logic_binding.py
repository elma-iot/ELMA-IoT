import pathlib,subprocess,tempfile,unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
class DisplayLogicBinding(unittest.TestCase):
 def test_active_driver_pins(self):
  vc=pathlib.Path('C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
  if not vc.exists():self.skipTest('MSVC required')
  headers=next(ROOT.glob('.pio/libdeps/*/ArduinoJson/src'))
  with tempfile.TemporaryDirectory() as directory:
   p=pathlib.Path(directory)
   (p/'run.cmd').write_text(f'call "{vc}" >nul\ncl /nologo /std:c++17 /EHsc /I"{headers}" /I"{ROOT/"src"}" /I"{ROOT/"include"}" "{ROOT/"tests/display_logic_binding_host.cpp"}" /Fe:"{p/"test.exe"}"\n')
   subprocess.run(['cmd','/c',str(p/'run.cmd')],cwd=p,check=True)
   subprocess.run([str(p/'test.exe')],check=True)
if __name__=='__main__':unittest.main()

