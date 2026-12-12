#!/bin/sh
###################################################
# Test stability
###################################################

count=1
while [ $count -gt 0 ];do
	./test_aes_cbc_huk_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_cbc_huk_script_kcapi.sh"
		exit 1
	fi
	./test_aes_cbc_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_cbc_script_kcapi.sh"
		exit 1
	fi
	./test_aes_cbc_ssk_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_cbc_ssk_script_kcapi.sh"
		exit 1
	fi
	./test_aes_ctr_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_ctr_script_kcapi.sh"
		exit 1
	fi
	./test_aes_ecb_huk_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_ecb_huk_script_kcapi.sh"
		exit 1
	fi
	./test_aes_ecb_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_ecb_script_kcapi.sh"
		exit 1
	fi
	./test_aes_ecb_ssk_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_aes_ecb_ssk_script_kcapi.sh"
		exit 1
	fi
	./test_des_cbc_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_des_cbc_script_kcapi.sh"
		exit 1
	fi
	./test_des_ecb_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_des_ecb_script_kcapi.sh"
		exit 1
	fi
	./test_hash_all_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_hash_all_script_kcapi.sh"
		exit 1
	fi
	./test_md5_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_md5_script_kcapi.sh"
		exit 1
	fi
	./test_rsa_1024_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_rsa_1024_script_kcapi.sh"
		exit 1
	fi
	./test_rsa_2048_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_rsa_2048_script_kcapi.sh"
		exit 1
	fi
	./test_rsa_512_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_rsa_512_script_kcapi.sh"
		exit 1
	fi
	./test_sha1_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_sha1_script_kcapi.sh"
		exit 1
	fi
	./test_sha224_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_sha224_script_kcapi.sh"
		exit 1
	fi
	./test_sha256_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_sha256_script_kcapi.sh"
		exit 1
	fi
	./test_sha384_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_sha384_script_kcapi.sh"
		exit 1
	fi
	./test_sha512_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_sha512_script_kcapi.sh"
		exit 1
	fi
	./test_skciper_all_script_kcapi.sh
	if [ $? -ne 0 ];then
		echo "test_skciper_all_script_kcapi.sh"
		exit 1
	fi

	echo "====================================================================> round: $count done"
	count=$(($count+1))
done

