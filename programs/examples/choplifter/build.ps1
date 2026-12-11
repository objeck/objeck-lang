$r='C:\Users\objec\Documents\Code\objeck-lang'
$env:PATH="$r\core\release\deploy-x64\bin;$r\core\release\deploy-x64\lib\native;$env:PATH"; $env:OBJECK_LIB_PATH="$r\core\release\deploy-x64\lib"
cd $r\programs\examples\choplifter
obc -src choplifter.obs,kit.obs,city.obs,world.obs,chopper.obs,sound.obs,fx.obs,actors.obs,story.obs -lib sdl2,sdl_gl,collect -dest $env:TEMP\choplifter.obe
