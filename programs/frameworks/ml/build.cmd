@echo off

set BASE_DIR=..\..\..

obc -src %BASE_DIR%\core\compiler\lib_src\ml_core.obs,%BASE_DIR%\core\compiler\lib_src\ml_sparse.obs,%BASE_DIR%\core\compiler\lib_src\ml_linear.obs,%BASE_DIR%\core\compiler\lib_src\ml_tree.obs,%BASE_DIR%\core\compiler\lib_src\ml_bayes.obs,%BASE_DIR%\core\compiler\lib_src\ml_neighbors.obs,%BASE_DIR%\core\compiler\lib_src\ml_cluster.obs,%BASE_DIR%\core\compiler\lib_src\ml_data.obs,%BASE_DIR%\core\compiler\lib_src\ml_svm.obs,%BASE_DIR%\core\compiler\lib_src\ml_outlier.obs,%BASE_DIR%\core\compiler\lib_src\ml_embed.obs -tar lib -lib gen_collect,csv -opt s3 -dest %BASE_DIR%\core\lib\ml.obl
copy /y %BASE_DIR%\core\lib\ml.obl %BASE_DIR%\core\release\deploy-x64\lib\ml.obl

obc -src %BASE_DIR%\programs\tests\prgm258.obs -lib csv,ml

if [%1] NEQ [test] goto test
	obr %BASE_DIR%\programs\tests\prgm258.obe
:test