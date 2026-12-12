#!/bin/sh
###################################################
# Test authorization func stability
###################################################

count=1
while [ $count -gt 0 ];do
        ./test_authorization_func.sh
        if [ $? -ne 0 ];then
                echo "test_authorization_func.sh"
                exit 1
        fi

        echo "round: $count done"
        count=$(($count+1))
done
