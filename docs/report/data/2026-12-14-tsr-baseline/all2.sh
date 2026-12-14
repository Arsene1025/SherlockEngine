cd "$(dirname "$0")"
CSO=/c/Users/User/Desktop/Nereides-Engine/x64/Release/Shaders/TaaPixelShader.cso
cp cso/taa_base.cso $CSO
python run.py B_on  KJW_EmisOn.json  300-316
python run.py B_off KJW_EmisOff.json 300-316
python run.py B_on2 KJW_EmisOn.json  300-316
cp cso/taa_byp.cso $CSO
python run.py Y_on  KJW_EmisOn.json  300-316
python run.py Y_off KJW_EmisOff.json 300-316
cp cso/taa_base.cso $CSO
echo DONE
