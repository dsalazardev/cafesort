# Fixture de smoke test

- Archivo: `bean_train_640.jpg`.
- Origen: `C:\Users\USUARIO\OneDrive\Escritorio\CAFE_DATASET\Fotos\1_20210810_123700_jpg.rf.ggzdQuItGkRl1lIZPRzn.jpg`.
- Dataset: Roboflow `cherrycoffeebeansegmentation`, licencia CC BY 4.0.
- Tamano: 640x640; 47,4 KB; sha256 `10d6cd1e722eb3512528016cd4d5495454d9910e168b65133e8ec2b5d6ebcbe5`.
- Es una imagen de *train*: sirve para el smoke test, no como metrica de precision.
- El dataset tiene 5 clases; el modelo tiene 4. No usar este fixture para afirmar exactitud.
- `wrong_size.jpg`: imagen sintetica 320x320 generada en PC para probar el rechazo de tamaño distinto de 640x640.
- `tail_ref.json`: referencia sintetica de `yolo26n-rv1106-tail.onnx` para el ancla (0,0); generada con ONNX Runtime en PC, no es un volcado de la placa.
